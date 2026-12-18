/*
 * Staged LoRa OTA install for MeshCore repeaters (see ota_stage.h).
 *
 * Runs at every start, before the DFU checks. Nothing to do unless the app left a record in the
 * settings page. The copy is done here, with nothing else running: the source is never written, so a
 * power cut only makes it start again at the next start.
 */

#include <stdbool.h>
#include <stdint.h>
#include "nrf.h"
#include "boards.h"
#include "dfu_types.h"
#include "ota_stage.h"

#define PAGE            4096u
#define SETTINGS_WORD0  (*(volatile uint32_t*) OTA_STAGE_PAGE)   // u16 bank_0, u16 bank_0_crc
#define OTA_STAGE_APPJUM 0xB1u   // GPREGRET: the app jumped here with its SoftDevice running (main.c)
#define OTA_STAGE_SERIAL 0x4Eu   // GPREGRET: serial-only DFU (DFU_MAGIC_SERIAL_ONLY_RESET, main.c)

// read by the app: this bootloader does staged installs (and from the QSPI flash, with rollback),
// a double reset with no USB host falls back to BLE DFU (main.c, otafix.patch), it starts the rescue
// firmware or (QSPI) heals / rolls back an app that crashes again and again (mcota3); the deliberate reset token,
// the rescue firmware that stays over a power cut and a DFU that clears the crash counter (mcota4)
#define FEATURES_ALL (OTA_STAGE_FEAT_STAGED | OTA_STAGE_FEAT_DBL_BLE | OTA_STAGE_FEAT_RESCUE | OTA_STAGE_FEAT_STICKY)
#ifdef OTA_STAGE_QSPI_SCK
  #define FEATURES (FEATURES_ALL | OTA_STAGE_FEAT_QSPI | OTA_STAGE_FEAT_HEAL | OTA_STAGE_FEAT_DFU_BACKUP)
#else
  #define FEATURES FEATURES_ALL
#endif
__attribute__((section(".otaStageInfo"), used))
const uint32_t ota_stage_info[2] = { OTA_STAGE_BL_INFO_MAGIC, FEATURES };

static uint32_t buf[PAGE / 4];
void wdt_feed(void);   // also main.c (the DFU button hold)

// CRC-32 as ota_stage_crc32(), 4 bits at a time (a 64 byte table): about 3x faster, for the checks
// at every start (self-heal, rescue firmware)
static const uint32_t crc_nib[16] = {
  0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
  0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
};

static uint32_t crc_mem(uint32_t crc, const uint8_t* p, uint32_t len) {
  crc = ~crc;
  while (len--) {
    crc ^= *p++;
    crc = (crc >> 4) ^ crc_nib[crc & 15u];
    crc = (crc >> 4) ^ crc_nib[crc & 15u];
  }
  return ~crc;
}

// CRC-32 of internal flash, the watchdog fed between pages
static uint32_t crc_flash(uint32_t addr, uint32_t size) {
  uint32_t crc = 0;
  for (uint32_t off = 0; off < size; off += PAGE) {
    wdt_feed();
    crc = crc_mem(crc, (const uint8_t*)(uintptr_t)(addr + off), size - off < PAGE ? size - off : PAGE);
  }
  return crc;
}

void wdt_feed(void) {
  if (NRF_WDT->RUNSTATUS) {
    for (uint32_t r = 0; r < 8; r++) {
      if (NRF_WDT->RREN & (1UL << r)) NRF_WDT->RR[r] = WDT_RR_RR_Reload;
    }
  }
}

static void nvmc(uint32_t mode) {
  NRF_NVMC->CONFIG = mode;
  while (NRF_NVMC->READY == 0) { }
}

static void flash_word(volatile uint32_t* at, uint32_t v) {
  nvmc(NVMC_CONFIG_WEN_Wen);
  *at = v;
  while (NRF_NVMC->READY == 0) { }
  nvmc(NVMC_CONFIG_WEN_Ren);
}

static void mark(const uint32_t* state) {
  flash_word((volatile uint32_t*) state, OTA_STAGE_SET);
}

// the copy runs the app's code over: the stock check must not trip on an old CRC (0 = no check)
static void no_crc_check(void) {
  if ((SETTINGS_WORD0 & 0xFFFF0000u) != 0) flash_word(&SETTINGS_WORD0, SETTINGS_WORD0 & 0x0000FFFFu);
}

// half an app: the stock code then stays in DFU (BLE OTA) until a normal update.
// Known limit: after no_crc_check() this is the 3rd write of the word since the erase (nWRITE is 2).
// It only happens when a copy went wrong half way, and it only turns more bits to 0 (the word ends 0),
// so it is left as it is rather than make that rare path more complex.
static void no_valid_app(void) {
  if ((SETTINGS_WORD0 & 0x0000FFFFu) != 0) flash_word(&SETTINGS_WORD0, SETTINGS_WORD0 & 0xFFFF0000u);
}

// Sticky rescue (see OtaStage.h): one erased word of the want area gets kind; none left: nothing (the app erases them)
static __attribute__((noinline)) void want_write(uint32_t kind) {
  if (!ota_rescue_info()) return;
  for (uint32_t i = 0; i < OTA_RESCUE_WANT_WORDS; i++) {
    if (*ota_rescue_want_word(i) == 0xFFFFFFFFu) {
      flash_word(ota_rescue_want_word(i), kind);
      return;
    }
  }
}

// out of line: called more than once (the T114 bootloader has no bytes to spare)
static __attribute__((noinline)) bool want_has(uint32_t kind) { return ota_rescue_want_has(kind); }

// every active word is written again, with 0: a second write, no erase (nWRITE is 2)
static void want_clear(void) {
  if (!ota_rescue_info()) return;
  for (uint32_t i = 0; i < OTA_RESCUE_WANT_WORDS; i++) {
    uint32_t v = *ota_rescue_want_word(i);
    if (v == OTA_RESCUE_WANT || v == OTA_RESCUE_RETRY) flash_word(ota_rescue_want_word(i), 0);
  }
}

/*------------------------------------------------------------------*/
/* QSPI flash (Xiao nRF52840): reads only, single line, 8 MHz
 *------------------------------------------------------------------*/
#ifdef OTA_STAGE_QSPI_SCK

static bool qspi_wait(void) {
  for (uint32_t n = 0; n < 8000000u; n++) {
    if (NRF_QSPI->EVENTS_READY) {
      NRF_QSPI->EVENTS_READY = 0;
      return true;
    }
  }
  return false;
}

static bool qspi_cmd(uint8_t opcode, uint32_t len) {   // len: opcode + data bytes
  NRF_QSPI->EVENTS_READY = 0;
  NRF_QSPI->CINSTRCONF = opcode | (len << QSPI_CINSTRCONF_LENGTH_Pos)
                         | QSPI_CINSTRCONF_LIO2_Msk | QSPI_CINSTRCONF_LIO3_Msk;
  return qspi_wait();
}

static bool qspi_on;

// the flash is done with a write or an erase (status WIP 0); a 64 KB erase may take a second or two
static bool qspi_idle(void) {
  for (uint32_t n = 0; n < 4000000u; n++) {
    if ((n & 0xFFFu) == 0) wdt_feed();
    if (!qspi_cmd(0x05, 2)) return false;                      // read status
    if ((NRF_QSPI->CINSTRDAT0 & 1u) == 0) return true;
  }
  return false;
}

// boards that switch the flash's supply: on, as the app does at start (after a reset the pins float)
static void qspi_power(void) {
#ifdef OTA_STAGE_QSPI_PWR_1
  nrf_gpio_cfg_output(OTA_STAGE_QSPI_PWR_1);
  nrf_gpio_pin_set(OTA_STAGE_QSPI_PWR_1);
#endif
#ifdef OTA_STAGE_QSPI_PWR_2
  nrf_gpio_cfg_output(OTA_STAGE_QSPI_PWR_2);
  nrf_gpio_pin_set(OTA_STAGE_QSPI_PWR_2);
#endif
#if defined(OTA_STAGE_QSPI_PWR_1) || defined(OTA_STAGE_QSPI_PWR_2)
  NRFX_DELAY_US(5000);   // the supply comes up, then the flash (well under 1 ms)
#endif
}

// The app leaves the flash in deep power down, where it ignores everything but 0xAB: also the status
// reads the QSPI peripheral makes on ACTIVATE, which then never ends. So 0xAB goes out by hand on the
// pins first (SPI mode 0, WP and HOLD high), before the peripheral takes them.
static void qspi_wake(void) {
  nrf_gpio_pin_set(OTA_STAGE_QSPI_CSN);
  nrf_gpio_cfg_output(OTA_STAGE_QSPI_CSN);
  nrf_gpio_pin_clear(OTA_STAGE_QSPI_SCK);
  nrf_gpio_cfg_output(OTA_STAGE_QSPI_SCK);
  nrf_gpio_cfg_output(OTA_STAGE_QSPI_IO0);
  nrf_gpio_pin_set(OTA_STAGE_QSPI_IO2);
  nrf_gpio_cfg_output(OTA_STAGE_QSPI_IO2);
  nrf_gpio_pin_set(OTA_STAGE_QSPI_IO3);
  nrf_gpio_cfg_output(OTA_STAGE_QSPI_IO3);
  nrf_gpio_pin_clear(OTA_STAGE_QSPI_CSN);
  for (int b = 7; b >= 0; b--) {
    nrf_gpio_pin_write(OTA_STAGE_QSPI_IO0, (0xABu >> b) & 1u);
    nrf_gpio_pin_set(OTA_STAGE_QSPI_SCK);
    nrf_gpio_pin_clear(OTA_STAGE_QSPI_SCK);
  }
  nrf_gpio_pin_set(OTA_STAGE_QSPI_CSN);
  NRFX_DELAY_US(50);                                           // tRES1: well under 50 us
}

static bool qspi_begin(void) {
  if (qspi_on) return true;
  // After the app's jump to Bluetooth DFU (its SoftDevice running) the QSPI interrupt may still be on, as the app's
  // flash driver left it, and the SoftDevice now forwards it to this bootloader, which has no handler (Default_Handler
  // spins): the first READY hung the start until the app's watchdog reset it (Wio Tracker L1 Pro, mcota4/5). Polled
  // here, so no interrupt at all
  NRF_QSPI->INTENCLR = 0xFFFFFFFFu;
#ifndef OTA_STAGE_HOST_TEST
  NVIC_DisableIRQ(QSPI_IRQn);
  NVIC_ClearPendingIRQ(QSPI_IRQn);
#endif
  qspi_power();
  qspi_wake();
  NRF_QSPI->PSEL.SCK = OTA_STAGE_QSPI_SCK;
  NRF_QSPI->PSEL.CSN = OTA_STAGE_QSPI_CSN;
  NRF_QSPI->PSEL.IO0 = OTA_STAGE_QSPI_IO0;
  NRF_QSPI->PSEL.IO1 = OTA_STAGE_QSPI_IO1;
  NRF_QSPI->PSEL.IO2 = OTA_STAGE_QSPI_IO2;
  NRF_QSPI->PSEL.IO3 = OTA_STAGE_QSPI_IO3;
  NRF_QSPI->IFCONFIG0 = 0;                                     // FASTREAD, PP, 24 bit addresses
  NRF_QSPI->IFCONFIG1 = (1u << QSPI_IFCONFIG1_SCKDELAY_Pos) | (3u << QSPI_IFCONFIG1_SCKFREQ_Pos);   // 32/4 MHz
  NRF_QSPI->ENABLE = 1;
  NRF_QSPI->EVENTS_READY = 0;
  NRF_QSPI->TASKS_ACTIVATE = 1;
  if (qspi_wait() && qspi_idle()) {                           // a write may still be going on
    qspi_on = true;
    return true;
  }
  NRF_QSPI->TASKS_DEACTIVATE = 1;
  *(volatile uint32_t*) 0x40029010ul = 1;   // anomaly 122: QSPI keeps drawing current otherwise
  *(volatile uint32_t*) 0x40029054ul = 1;
  NRF_QSPI->ENABLE = 0;
  return false;
}

static bool qspi_awake;   // leave the flash out of deep power down: the app's file system driver may not wake it

static void qspi_end(void) {
  if (!qspi_on) return;
  if (!qspi_awake) qspi_cmd(0xB9, 1);       // deep power down: under 1 uA instead of ~15 uA standby
  NRF_QSPI->TASKS_DEACTIVATE = 1;
  *(volatile uint32_t*) 0x40029010ul = 1;   // anomaly 122: QSPI keeps drawing current otherwise
  *(volatile uint32_t*) 0x40029054ul = 1;
  NRF_QSPI->ENABLE = 0;
  qspi_on = false;
  qspi_awake = false;
}

static bool qspi_read(uint32_t addr, uint32_t len) {
  NRF_QSPI->READ.SRC = OTA_STAGE_QSPI_BASE + addr;   // the layout's 2 MB start at the base (OtaStage.h)
  NRF_QSPI->READ.DST = (uint32_t)(uintptr_t) buf;
  NRF_QSPI->READ.CNT = len;
  NRF_QSPI->EVENTS_READY = 0;
  NRF_QSPI->TASKS_READSTART = 1;
  return qspi_wait();
}

// DFU backup (see OtaStage.h): the peripheral sends the write enable itself; then the status is polled
static bool qspi_write(uint32_t addr, uint32_t len) {   // len: a multiple of 4, from buf
  NRF_QSPI->WRITE.DST = OTA_STAGE_QSPI_BASE + addr;
  NRF_QSPI->WRITE.SRC = (uint32_t)(uintptr_t) buf;
  NRF_QSPI->WRITE.CNT = len;
  NRF_QSPI->EVENTS_READY = 0;
  NRF_QSPI->TASKS_WRITESTART = 1;
  return qspi_wait() && qspi_idle();
}

static bool qspi_erase(uint32_t addr, uint32_t len) {   // len: 0 = 4 KB, 1 = 64 KB
  NRF_QSPI->ERASE.PTR = OTA_STAGE_QSPI_BASE + addr;
  NRF_QSPI->ERASE.LEN = len;
  NRF_QSPI->EVENTS_READY = 0;
  NRF_QSPI->TASKS_ERASESTART = 1;
  return qspi_wait() && qspi_idle();
}

#endif

// one page of the source into buf (len: a multiple of 4)
static bool src_read(uint32_t flags, uint32_t addr, uint32_t len) {
  if (flags & OTA_STAGE_SRC_QSPI) {
#ifdef OTA_STAGE_QSPI_SCK
    if ((addr & 3u) != 0 || len > OTA_STAGE_QSPI_SIZE || addr > OTA_STAGE_QSPI_SIZE - len) return false;
    return qspi_begin() && qspi_read(addr, len);
#else
    return false;
#endif
  }
  if ((addr & 3u) != 0 || addr < DFU_BANK_0_REGION_START || addr >= BOOTLOADER_REGION_START
      || len > BOOTLOADER_REGION_START - addr) return false;
  for (uint32_t w = 0; w < len / 4; w++) buf[w] = ((const uint32_t*)(uintptr_t) addr)[w];
  return true;
}

static bool src_crc(uint32_t flags, uint32_t addr, uint32_t size, uint32_t want) {
  uint32_t crc = 0;
  for (uint32_t off = 0; off < size; off += PAGE) {
    uint32_t n = size - off < PAGE ? size - off : PAGE;
    if (!src_read(flags, addr + off, (n + 3) & ~3u)) return false;
    crc = crc_mem(crc, (const uint8_t*) buf, n);
    wdt_feed();
  }
  return crc == want;
}

static bool app_crc(uint32_t size, uint32_t want) {
  return crc_flash(DFU_BANK_0_REGION_START, size) == want;
}

// the image at src over the app, page by page; pages already the same are left as they are
// vectors_last: the first page (the vector table) is erased first and written last, so a power cut half way
// leaves an app that does not look bootable (app_bootable()) rather than half of one that does
static bool copy_pages(uint32_t flags, uint32_t src, uint32_t size, bool vectors_last) {
  uint32_t dst = DFU_BANK_0_REGION_START;
  uint32_t pages = (size + PAGE - 1) / PAGE;
  if (vectors_last && pages > 1 && *(volatile uint32_t*)(uintptr_t) dst != 0xFFFFFFFFu) {
    nvmc(NVMC_CONFIG_WEN_Een);
    NRF_NVMC->ERASEPAGE = dst;
    while (NRF_NVMC->READY == 0) { }
    nvmc(NVMC_CONFIG_WEN_Ren);
  }
  for (uint32_t i = 0; i < pages; i++) {
    uint32_t off = (vectors_last && pages > 1 ? (i + 1) % pages : i) * PAGE;
    wdt_feed();
    uint32_t n = size - off < PAGE ? size - off : PAGE;
    if (!src_read(flags, src + off, (n + 3) & ~3u)) return false;
    for (uint32_t w = (n + 3) / 4; w < PAGE / 4; w++) buf[w] = 0xFFFFFFFFu;   // after the image: erased
    volatile uint32_t* to = (volatile uint32_t*)(uintptr_t)(dst + off);
    bool same = true;
    for (uint32_t w = 0; w < PAGE / 4 && same; w++) same = to[w] == buf[w];
    if (same) continue;
    nvmc(NVMC_CONFIG_WEN_Een);
    NRF_NVMC->ERASEPAGE = dst + off;
    while (NRF_NVMC->READY == 0) { }
    nvmc(NVMC_CONFIG_WEN_Wen);
    bool down = vectors_last && off == 0;   // the vector table's own words last of all
    for (uint32_t k = 0; k < PAGE / 4; k++) {
      uint32_t w = down ? PAGE / 4 - 1 - k : k;
      to[w] = buf[w];
      while (NRF_NVMC->READY == 0) { }
    }
    nvmc(NVMC_CONFIG_WEN_Ren);
  }
  return true;
}

static bool copy(uint32_t flags, uint32_t src, uint32_t size) { return copy_pages(flags, src, size, false); }

// the app ends where the rescue firmware starts, when there is one
static uint32_t app_end(void) {
  return ota_rescue_info() ? OTA_RESCUE_START : BOOTLOADER_REGION_START;
}

static bool fits(uint32_t size) {
  return size > 0 && size <= app_end() - DFU_BANK_0_REGION_START;
}

// an image in the internal flash must lie after the pages the copy writes (it reads it again after a power cut)
static bool src_clear(uint32_t flags, uint32_t src, uint32_t size) {
  if (flags & OTA_STAGE_SRC_QSPI) return true;
  return src >= DFU_BANK_0_REGION_START + ((size + PAGE - 1) & ~(PAGE - 1));
}

#ifdef OTA_STAGE_QSPI_SCK
// self-heal: the image at src (CRC-32 crc) over a changed app again; false when the source is not good
static bool restore(uint32_t flags, uint32_t src, uint32_t size, uint32_t crc) {
  if (!fits(size) || !src_clear(flags, src, size) || !src_crc(flags, src, size, crc)) return false;
  no_crc_check();
  for (int tries = 0; tries < 2; tries++) {
    if (copy_pages(flags, src, size, true) && app_crc(size, crc)) return true;
  }
  no_valid_app();   // half an app: better the rescue firmware or DFU than starting it
  return true;
}
#endif

// main.c: a long flash copy starts, a reset during it is no double reset (the window opens before this work).
// Weak: the host test has no main.c
__attribute__((weak)) void ota_stage_busy(void) { }

// the old image back from the QSPI flash (only with OTA_STAGE_BACKUP)
static void roll_back(const ota_stage_t* r) {
  ota_stage_busy();
  if (!fits(r->backup_size) || !src_crc(r->flags, r->backup, r->backup_size, r->backup_crc)) {
    // the backup is gone: fine if the new image is in place, not when either copy stopped half way
    if (r->rb_started == OTA_STAGE_SET || r->installed != OTA_STAGE_SET) no_valid_app();
    mark(&r->failed);
    return;
  }
  if (r->rb_started != OTA_STAGE_SET) mark(&r->rb_started);
  no_crc_check();
  for (int tries = 0; tries < 2; tries++) {
    if (copy(r->flags, r->backup, r->backup_size) && app_crc(r->backup_size, r->backup_crc)) {
      mark(&r->rb_done);
      return;
    }
  }
  no_valid_app();
  mark(&r->failed);
}

static void mark_boot(const ota_stage_t* r, uint32_t used) {
  if (used == 0) mark(&r->boots);
  else if (used - 1 < OTA_STAGE_TRIAL_BOOTS - 1) mark(&r->boots_extra[used - 1]);
}

static void install(const ota_stage_t* r) {
  ota_stage_busy();
  bool backup = (r->flags & OTA_STAGE_BACKUP) != 0;
  bool ok = fits(r->size) && src_clear(r->flags, r->src, r->size);
  if (!ok || !src_crc(r->flags, r->src, r->size, r->crc)) {
    if (r->started != OTA_STAGE_SET) {
      mark(&r->failed);   // nothing done: the old app runs on
    } else if (backup) {
      roll_back(r);
    } else {
      no_valid_app();
      mark(&r->failed);
    }
    return;
  }
  if (r->started != OTA_STAGE_SET) mark(&r->started);
  no_crc_check();
  for (int tries = 0; tries < 2; tries++) {
    if (copy(r->flags, r->src, r->size) && app_crc(r->size, r->crc)) {
      want_clear();   // a new image: the rescue firmware is not wanted any more (before the mark: a cut in between starts again)
      mark(&r->installed);
      if (backup) mark_boot(r, ota_stage_boots_used(r));   // counts the first trial start
      return;
    }
  }
  if (backup) {
    roll_back(r);
  } else {
    no_valid_app();
    mark(&r->failed);
  }
}

#ifdef OTA_STAGE_QSPI_SCK
// After OTA_BOOT_CRASHES crashes in a row or with no valid app (QSPI boards; the others start the rescue
// firmware): the app the last record put in place is checked. Damaged (CRC-32): the same image again from the
// QSPI flash, else the older one. Whole: a bug in it. An image still on trial (not confirmed) goes back to the
// image that ran before, as at the end of a trial. A confirmed one stays: it ran well once, so the cause may be
// the data or the hardware, and going back would lose a good update; the app is just started (the counter keeps
// its value: nothing is written, the next crash counts on, and the app's 10 minutes up start it again).
// True when the app was changed. A normal DFU erases the records, so a new image is never undone.
static bool heal(void) {
  const ota_stage_t* r = ota_stage_find();
  if (r == 0 || r->failed == OTA_STAGE_SET || r->dst != DFU_BANK_0_REGION_START || r->installed != OTA_STAGE_SET
      || !(r->flags & OTA_STAGE_BACKUP)) return false;
  ota_stage_busy();
  bool changed = false;
  bool confirmed = r->confirmed == OTA_STAGE_SET;
  if (r->rb_done == OTA_STAGE_SET) {   // already the older one: only a damaged copy of it is put back
    if (!app_crc(r->backup_size, r->backup_crc)) changed = restore(r->flags, r->backup, r->backup_size, r->backup_crc);
  } else {
    bool whole = app_crc(r->size, r->crc);
    if (!whole && restore(r->flags, r->src, r->size, r->crc)) {
      changed = true;
    } else if (!(whole && confirmed)) {   // (whole and confirmed: left as it is)
      roll_back(r);
      changed = r->rb_done == OTA_STAGE_SET;   // a damaged backup: roll_back() only marks the record failed
    }
  }
  qspi_end();
  return changed;
}
#endif

static bool app_bootable(void);

#define RR_CRASH (POWER_RESETREAS_DOG_Msk | POWER_RESETREAS_LOCKUP_Msk | POWER_RESETREAS_SREQ_Msk)

// this start came from the watchdog, a CPU lockup or a soft reset only (the app clears RESETREAS: it is this reset's)
static bool crash_reset(void) {
  uint32_t rr = NRF_POWER->RESETREAS;
  return (rr & RR_CRASH) && (rr & ~RR_CRASH) == 0;
}

#ifdef OTA_STAGE_QSPI_SCK
// DFU backup (see OtaStage.h)

// bytes of the app up to its last programmed word (the file system starts at OTA_RESCUE_END; a QSPI board has
// no rescue firmware). Pages an older, bigger image left after it count too: harmless, they are copied as well.
static uint32_t app_used(void) {
  const uint32_t* p = (const uint32_t*)(uintptr_t) OTA_RESCUE_END;
  while ((uintptr_t) p > DFU_BANK_0_REGION_START && p[-1] == 0xFFFFFFFFu) p--;
  return (uint32_t)((uintptr_t) p - DFU_BANK_0_REGION_START);
}

// the app has this word in it (aligned): OTA_STAGE_MAGIC, it reads the records (ota_stage_find()) and so can confirm;
// OTA_QSPI_FREE_MAGIC, it leaves the backup in the QSPI flash alone
static bool app_has(uint32_t size, uint32_t word) {
  for (uint32_t a = DFU_BANK_0_REGION_START; a + 4 <= DFU_BANK_0_REGION_START + size; a += 4) {
    if (*(const uint32_t*)(uintptr_t) a == word) return true;
  }
  return false;
}

// the header, when it is one (into buf)
static const ota_dfu_hdr_t* hdr_read(void) {
  const ota_dfu_hdr_t* h = (const ota_dfu_hdr_t*) buf;
  if (!qspi_read(OTA_DFU_HDR_ADDR, sizeof(*h)) || h->magic != OTA_DFU_HDR_MAGIC || h->inv != ~OTA_DFU_HDR_MAGIC
      || h->size == 0 || h->size > OTA_DFU_BACKUP_MAX) return 0;
  return h;
}

static bool hdr_is(uint32_t size, uint32_t crc) {
  const ota_dfu_hdr_t* h = hdr_read();
  return h != 0 && h->size == size && h->crc == crc;
}

static bool hdr_write(uint32_t size, uint32_t crc) {
  if (!qspi_erase(OTA_DFU_HDR_ADDR, 0)) return false;
  buf[0] = OTA_DFU_HDR_MAGIC;
  buf[1] = size;
  buf[2] = crc;
  buf[3] = ~OTA_DFU_HDR_MAGIC;
  return qspi_write(OTA_DFU_HDR_ADDR, 16);
}

// the app leaves the QSPI flash from OTA_DFU_BACKUP_ADDR on alone (see OtaStage.h); the flash is begun when true
static bool qspi_free(uint32_t size) {
  if (app_has(size, OTA_QSPI_FREE_MAGIC)) return qspi_begin();
  if (!app_has(size, OTA_QSPI_FS1M_MAGIC)) return false;
  qspi_awake = true;   // its files are in the flash: as the app expects it
  if (!qspi_begin() || !qspi_read(OTA_QSPI_SIG_ADDR, 8)) return false;
  return buf[0] == OTA_QSPI_FREE_MAGIC && buf[1] == ~OTA_QSPI_FREE_MAGIC;
}

// Before a BLE/USB DFU (main.c): the running app to the QSPI flash. The header is erased
// first and written last, so a power cut leaves no header rather than a wrong one. A few seconds for a big app.
// Not for a serial DFU (the 1200 baud touch): a host tool such as adafruit-nrfutil looks for the port right after it.
void ota_stage_dfu_backup(void) {
  if ((NRF_POWER->GPREGRET & 0xFFu) == OTA_STAGE_SERIAL) return;
  uint32_t size = app_used();
  if (!app_bootable() || !qspi_free(size)) {   // (its files may be there)
    qspi_end();
    return;
  }
  uint32_t crc = crc_flash(DFU_BANK_0_REGION_START, size);
  const ota_stage_t* r = ota_stage_find();
  if (r != 0 && ota_stage_on_trial(r)) {
    // not this one: the image before it is the good one, and the LoRa OTA put it there (the header follows it)
    if ((r->flags & OTA_STAGE_SRC_QSPI) && r->backup == OTA_DFU_BACKUP_ADDR && !hdr_is(r->backup_size, r->backup_crc)) {
      hdr_write(r->backup_size, r->backup_crc);
    }
  } else if (size <= OTA_DFU_BACKUP_MAX && !hdr_is(size, crc) && qspi_erase(OTA_DFU_HDR_ADDR, 0)) {
    bool ok = true;
    for (uint32_t off = 0; ok && off < size; off += PAGE) {
      if ((off & 0xFFFFu) == 0) ok = qspi_erase(OTA_DFU_BACKUP_ADDR + off, 1);
      uint32_t n = size - off < PAGE ? size - off : PAGE;
      for (uint32_t w = 0; w < PAGE / 4; w++) buf[w] = ((const uint32_t*)(uintptr_t)(DFU_BANK_0_REGION_START + off))[w];
      ok = ok && qspi_write(OTA_DFU_BACKUP_ADDR + off, n);   // n: app_used() is a multiple of 4
    }
    if (ok && src_crc(OTA_STAGE_SRC_QSPI, OTA_DFU_BACKUP_ADDR, size, crc)) hdr_write(size, crc);
  }
  qspi_end();
}

// At a start with no record (a DFU erased them) and a DFU backup: a record for the app as after a LoRa OTA.
// A changed app runs on trial (this start is its first), the same one gets a confirmed record. Written once:
// the next start finds it.
static void dfu_record(void) {
  ota_stage_t* slot = ota_stage_free_slot();
  // only on a page with no record at all (a DFU erased it), not after a half-written one; and the QSPI flash is
  // not touched for an app that may keep its files there (it may not wake the flash from deep power down)
  uint32_t size = app_used();
  if (slot != (ota_stage_t*)(uintptr_t)(OTA_STAGE_PAGE + OTA_STAGE_FIRST) || !app_bootable() || !qspi_free(size)) return;
  const ota_dfu_hdr_t* h = hdr_read();
  if (h == 0) return;
  ota_stage_t t;
  uint32_t* w = (uint32_t*) &t;
  for (uint32_t k = 0; k < OTA_STAGE_SLOT / 4; k++) w[k] = OTA_STAGE_UNSET;
  t.magic = OTA_STAGE_MAGIC;
  t.version = OTA_STAGE_VERSION;
  t.flags = OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP | OTA_STAGE_FROM_DFU;
  t.dst = DFU_BANK_0_REGION_START;
  t.src = 0xFFFFFFFFu;   // no copy of the new image: heal() can only roll it back
  t.size = size;
  t.crc = crc_flash(DFU_BANK_0_REGION_START, size);
  t.backup = OTA_DFU_BACKUP_ADDR;
  t.backup_size = h->size;
  t.backup_crc = h->crc;
  t.head_crc = ota_stage_head_crc(&t);
  t.started = OTA_STAGE_SET;
  t.installed = OTA_STAGE_SET;
  // an app that cannot confirm (it does not read the records): a confirmed record, no trial
  if (t.crc == t.backup_crc || !app_has(size, OTA_STAGE_MAGIC)) t.confirmed = OTA_STAGE_SET;
  else t.boots = OTA_STAGE_SET;   // this start: trial start 1
  for (uint32_t k = 0; k < OTA_STAGE_SLOT / 4; k++) {
    if (w[k] != OTA_STAGE_UNSET) flash_word((volatile uint32_t*) slot + k, w[k]);
  }
}
#else
void ota_stage_dfu_backup(void) { }
#endif

void ota_stage_run(void) {
  wdt_feed();
  const ota_stage_t* r = ota_stage_find();
  if (r == 0) {
#ifdef OTA_STAGE_QSPI_SCK
    dfu_record();
    qspi_end();
#endif
    return;
  }
  if (r->failed == OTA_STAGE_SET || r->rb_done == OTA_STAGE_SET) return;
  if (r->dst != DFU_BANK_0_REGION_START) {
    mark(&r->failed);
    return;
  }

  if (r->rb_started == OTA_STAGE_SET) {
    roll_back(r);   // a power cut while going back
  } else if (r->installed != OTA_STAGE_SET) {
    install(r);
  } else if ((r->flags & OTA_STAGE_BACKUP) && r->rb_request == OTA_STAGE_SET) {
    roll_back(r);   // `ota rollback`
  } else if (ota_stage_on_trial(r)) {
    if ((r->flags & OTA_STAGE_FROM_DFU) && !crash_reset()) {
      // after a DFU only crashes count: a companion may be switched off and on before its app connects.
      // No CRC of the app here either: ~0.2 s on every start until the app confirms, and it moved the
      // double reset window (check_dfu_mode) so late that a quick double press on RST only restarted the app
    } else if (!app_crc(r->size, r->crc)) {
      mark(&r->failed);   // the app was changed some other way (e.g. by SWD): no more trial
    } else {
      uint32_t used = ota_stage_boots_used(r);
      if (used >= OTA_STAGE_TRIAL_BOOTS) {
        roll_back(r);
      } else {
        mark_boot(r, used);
      }
    }
  }
#ifdef OTA_STAGE_QSPI_SCK
  qspi_end();
#endif
  wdt_feed();
}

/*------------------------------------------------------------------*/
/* Rescue firmware and the crash counter (see ota_stage.h)
 *------------------------------------------------------------------*/
// the app's vector table looks like one (a power cut while heal() copied leaves it erased)
static bool app_bootable(void) {
  const uint32_t* v = (const uint32_t*)(uintptr_t) DFU_BANK_0_REGION_START;
  return v[0] >= 0x20000000u && v[0] <= 0x20040000u && (v[1] & 1u) && v[1] > DFU_BANK_0_REGION_START
         && v[1] < app_end();
}

// the rescue firmware is there and whole, and looks like an app for this place
static bool rescue_ok(void) {
  const ota_rescue_info_t* i = ota_rescue_info();
  if (i == 0) return false;
  const uint32_t* v = (const uint32_t*)(uintptr_t) OTA_RESCUE_START;
  if (v[0] < 0x20000000u || v[0] > 0x20040000u || (v[1] & 1u) == 0 || v[1] < OTA_RESCUE_START
      || v[1] >= OTA_RESCUE_START + i->size) return false;
  return crc_flash(OTA_RESCUE_START, i->size) == i->crc;
}

// After ota_stage_run(), unless a DFU was asked for. Counts crashes. After OTA_BOOT_CRASHES in a row, or with
// no valid app: on QSPI boards the app is healed or rolled back (heal()), on the others true: start the rescue
// firmware (it is there and whole) instead of the app. The rescue firmware stays the one that starts (sticky,
// OTA_RESCUE_WANT) until it asks for the app (OTA_BOOT_TRY_MAIN) or a new image or a DFU comes.
// no jump threading: it copied the tail of this function for each way through it (the T114 bootloader was full)
__attribute__((optimize("no-thread-jumps"))) bool ota_stage_boot_rescue(bool app_valid) {
  uint32_t g = NRF_POWER->GPREGRET2 & 0xFFu, was = g;
  bool now = false, try_main = false;
  if (g == OTA_BOOT_TRY_MAIN) {
    g = OTA_BOOT_ARMED + OTA_BOOT_CRASHES - 1;   // one more crash and it is back
    try_main = true;
    if (!want_has(OTA_RESCUE_RETRY)) want_write(OTA_RESCUE_RETRY);   // the next try is a late one
  } else if (g == OTA_BOOT_RESCUE_NOW) {
    g = OTA_BOOT_ARMED + OTA_BOOT_CRASHES;
    now = true;
  } else if (g == OTA_BOOT_DELIBERATE) {
    g = OTA_BOOT_ARMED;   // not a crash, and guarded from here on (count 0)
  } else if (ota_boot_armed(g)) {
    if (crash_reset()) {
      if ((g & 0x0Fu) < 0x0Fu) g++;
    } else {
      g = 0;   // the reset pin, a wake from System OFF...: not a crash
    }
  }
  if (!app_bootable()) app_valid = false;
  bool trouble = !app_valid || (ota_boot_armed(g) && (g & 0x0Fu) >= OTA_BOOT_CRASHES);
#ifdef OTA_STAGE_QSPI_SCK
  // QSPI boards have no rescue firmware: the app is put right from the QSPI flash, and gets 3 new tries
  if (trouble && !now && heal()) {
    g = OTA_BOOT_ARMED;
    trouble = false;
  }
#endif
  bool sticky = !try_main && want_has(OTA_RESCUE_WANT);   // a flag word read: no CRC at a normal start
  bool rescue = (now || trouble || sticky) && rescue_ok();
  if (rescue && trouble && !sticky && !now) want_write(OTA_RESCUE_WANT);   // so a power cut or the reset pin keeps it
  // an app with no vector table (a cut while heal() copied, nothing to heal it from): not started
  if (!rescue && !app_bootable()) no_valid_app();
  if (g != was) NRF_POWER->GPREGRET2 = g;
  wdt_feed();
  return rescue;
}

// A DFU the app asked for (GPREGRET is one of the DFU magics: USB, serial, the 1200 baud touch, BLE), where
// ota_stage_boot_rescue() is not called. An armed counter then stays as the app left it, and the next start
// (the new image, after the reset the DFU ends with) would count as a crash: it is cleared. So is the
// deliberate token the app writes before such a reset (OTA_BOOT_DELIBERATE).
// A DFU also ends the sticky rescue: a new image may come. Not with the app's SoftDevice running
// (DFU_MAGIC_OTA_APPJUM): it owns the flash then.
void ota_stage_dfu_entry(void) {
  // with the app's SoftDevice up, POWER is its (a write here would fault): the app wrote 0 or 0xBD itself
  if ((NRF_POWER->GPREGRET & 0xFFu) == OTA_STAGE_APPJUM) return;
  uint32_t g = NRF_POWER->GPREGRET2 & 0xFFu;
  if (ota_boot_armed(g) || g == OTA_BOOT_DELIBERATE) NRF_POWER->GPREGRET2 = 0;
  want_clear();
}

#ifndef OTA_STAGE_HOST_TEST
#include "nrf_sdm.h"
#include "bootloader_util.h"

// as bootloader_app_start(), at the rescue firmware (the SoftDevice is there: our boards all have one)
void ota_stage_start_rescue(void) {
  NVIC->ICER[0] = 0xFFFFFFFFu;
  NVIC->ICPR[0] = 0xFFFFFFFFu;
  NVIC->ICER[1] = 0xFFFFFFFFu;
  NVIC->ICPR[1] = 0xFFFFFFFFu;
  if (sd_softdevice_vector_table_base_set(OTA_RESCUE_START) != NRF_SUCCESS) {
    *(uint32_t*) 0x20000000u = OTA_RESCUE_START;   // the MBR's forward address
  }
  bootloader_util_app_start(OTA_RESCUE_START);
}
#endif
