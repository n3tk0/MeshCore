#pragma once

// "Staged" LoRa OTA install, done by our OTAFIX bootloader (bootloader/ in this repo).
// The same file is in the bootloader as src/ota_stage.h: keep both the same.
//
// The app puts the whole new image somewhere the copy does not touch (the QSPI flash, or the internal
// flash after the running image), writes a record and resets. The bootloader checks the image and
// copies it over the app. The source stays as it is, so a power cut only makes the copy start again.
//
// Rollback (QSPI only): the app also keeps the running image in the QSPI flash. The new image then
// runs "on trial": if the app does not confirm it within OTA_STAGE_TRIAL_BOOTS starts, or asks for it
// (`ota rollback`), the bootloader copies the old image back.
//
// Records: slots of 128 bytes in the bootloader settings page, after bootloader_settings_t. Each is
// written once; its state words only go from 0xFFFFFFFF to 0 (no erase). The last slot counts, when valid.
// A normal DFU (UF2, BLE) erases the page and with it every record.

#include <stdint.h>

#define OTA_STAGE_PAGE          0xFF000u   // bootloader settings page
#define OTA_STAGE_FIRST         0x400u     // offset of the first slot (the settings use 28 bytes)
#define OTA_STAGE_SLOT          128u
#define OTA_STAGE_SLOTS         ((0x1000u - OTA_STAGE_FIRST) / OTA_STAGE_SLOT)   // 24
#define OTA_STAGE_MAGIC         0x5453434Du   // "MCST"
#define OTA_STAGE_VERSION       1u
#define OTA_STAGE_TRIAL_BOOTS   3u      // 1..14 (boots + boots_extra[] live in the old reserved words)
#define OTA_STAGE_QSPI_SIZE     0x200000u   // the QSPI flash the layout uses (2 MB): sources must lie inside
// Where that 2 MB starts in the chip: 0 on the 2 MB boards; the last 2 MB of a bigger flash (SenseCAP X1, 8 MB:
// 0x600000), so a companion's file system keeps the rest. Every QSPI address in this file is from here: the
// bootloader (board.h) and the firmware (-D in the env) must name the same base.
#ifndef OTA_STAGE_QSPI_BASE
  #define OTA_STAGE_QSPI_BASE   0u
#endif

// flags
#define OTA_STAGE_SRC_QSPI      0x01u   // src (and backup) are addresses in the QSPI flash
#define OTA_STAGE_BACKUP        0x02u   // the old image is at backup: run the new one on trial
#define OTA_STAGE_FROM_DFU      0x04u   // the bootloader wrote it after a BLE/USB DFU (OTA_STAGE_FEAT_DFU_BACKUP)

#define OTA_STAGE_SET           0u            // a state word that happened
#define OTA_STAGE_UNSET         0xFFFFFFFFu   // ... and one that did not

typedef struct {
  uint32_t magic;
  uint32_t version;       // OTA_STAGE_VERSION
  uint32_t flags;
  uint32_t dst;           // where the app starts (must be the bootloader's app start)
  uint32_t src;           // the new image
  uint32_t size;          // bytes
  uint32_t crc;           // CRC-32 (IEEE, as zlib) of the new image
  uint32_t backup;        // the old image (OTA_STAGE_BACKUP)
  uint32_t backup_size;
  uint32_t backup_crc;
  uint32_t head_crc;      // CRC-32 of the words above
  // state, written by:
  uint32_t started;       // bootloader: copying the new image
  uint32_t installed;     // bootloader: the new image is in place and checked
  uint32_t boots;         // bootloader: trial boot 1 (0 when used; legacy: cleared low bits)
  uint32_t confirmed;     // app: the new image works
  uint32_t rb_request;    // app: go back to the old image
  uint32_t rb_started;    // bootloader: copying the old image back
  uint32_t rb_done;       // bootloader: the old image is back in place
  uint32_t failed;        // bootloader: gave up (bad source), the app was not touched
  uint32_t boots_extra[OTA_STAGE_TRIAL_BOOTS - 1];   // bootloader: trial boots 2..OTA_STAGE_TRIAL_BOOTS (0 when used)
  uint32_t reserved[13 - (OTA_STAGE_TRIAL_BOOTS - 1)];
} ota_stage_t;

#ifdef __cplusplus
static_assert(sizeof(ota_stage_t) == OTA_STAGE_SLOT, "ota_stage_t must fill one slot");
static_assert(OTA_STAGE_TRIAL_BOOTS >= 1 && OTA_STAGE_TRIAL_BOOTS <= 14, "OTA_STAGE_TRIAL_BOOTS: 1..14");
#else
_Static_assert(sizeof(ota_stage_t) == OTA_STAGE_SLOT, "ota_stage_t must fill one slot");
_Static_assert(OTA_STAGE_TRIAL_BOOTS >= 1 && OTA_STAGE_TRIAL_BOOTS <= 14, "OTA_STAGE_TRIAL_BOOTS: 1..14");
#endif

// The bootloader sets this in its own image so the app knows it can do a staged install: a word at
// OTA_STAGE_BL_INFO_ADDR, inside the bootloader's flash and read only. Old bootloaders never have it there.
#define OTA_STAGE_BL_INFO_MAGIC 0x31544F4Du   // "MOT1"
#define OTA_STAGE_BL_INFO_ADDR  0xFD7F8u      // last 8 bytes before the bootloader config (0xFD800)
// word at +4: features, bit 0 = staged install, bit 1 = QSPI source and rollback,
// bit 2 = a double reset with no USB host falls back to BLE DFU for 5 minutes (mcota2),
// bit 3 = starts the rescue firmware (below), bit 4 = self-heal (QSPI boards): after OTA_BOOT_CRASHES crashes in
// a row or with no valid app, the app of the last record is checked (CRC-32) and copied again from the QSPI flash
// when damaged; when it is whole, an image still on trial goes back to the older one, a confirmed one stays (mcota3;
// mcota3 itself also rolled back a confirmed one)
#define OTA_STAGE_FEAT_STAGED   0x01u
#define OTA_STAGE_FEAT_QSPI     0x02u
#define OTA_STAGE_FEAT_DBL_BLE  0x04u
#define OTA_STAGE_FEAT_RESCUE   0x08u
#define OTA_STAGE_FEAT_HEAL     0x10u
#define OTA_STAGE_FEAT_STICKY   0x20u   // mcota4: deliberate reset token, sticky rescue, a DFU clears the crash counter
#define OTA_STAGE_FEAT_DFU_BACKUP 0x40u // mcota4, QSPI boards: rollback after a BLE/USB DFU too (below)

// DFU backup (OTA_STAGE_FEAT_DFU_BACKUP). A BLE or USB DFU writes over the app in place, so the bootloader first
// copies the running app to the QSPI flash (OTA_DFU_BACKUP_ADDR, the LoRa OTA backup place) and writes a header
// (ota_dfu_hdr_t) after it. Skipped when the copy there is already this app, and when the app runs on trial (its
// backup, the image before it, is the good one: the header is pointed at that). The DFU erases the records; at the
// next start with no record the bootloader writes one (OTA_STAGE_FROM_DFU, src not usable): a changed app runs on
// trial against the backup as after a LoRa OTA, the same app gets a confirmed record (the DFU did not change it).
// The app confirms it, asks for `ota rollback`, or the trial runs out, all as for a LoRa OTA.
#define OTA_DFU_BACKUP_ADDR     0x130000u
#define OTA_DFU_HDR_ADDR        0x1FF000u   // the last 4 KB of the 2 MB flash (the app never reaches it)
#define OTA_QSPI_SIG_ADDR       0x1FE000u   // a companion's "the top of the QSPI flash is free" (below)
#define OTA_DFU_BACKUP_MAX      (OTA_QSPI_SIG_ADDR - OTA_DFU_BACKUP_ADDR)
#define OTA_DFU_HDR_MAGIC       0x314B424Du   // "MBK1"
// The bootloader only copies an app that has this word in it: it leaves the QSPI flash from OTA_DFU_BACKUP_ADDR on
// alone (our repeaters' QspiStorage layout, or no use of the QSPI flash at all). A companion with its file system
// in the QSPI flash (QSPIFLASH: Xiao, Wio Tracker L1...) and other firmware never have it. NRF52Board.cpp holds it.
#define OTA_QSPI_FREE_MAGIC     0x3146514Du   // "MQF1"
// A companion with its file system in the QSPI flash that keeps it to the first MB (QSPI_FS_1MB, after a one-time
// move of its files) has OTA_QSPI_FS1M_MAGIC in it instead, and writes {OTA_QSPI_FREE_MAGIC, ~OTA_QSPI_FREE_MAGIC} at
// OTA_QSPI_SIG_ADDR once its file system is that small: then too the bootloader may copy. Never written by a firmware
// that may use the top of the flash, and a firmware without OTA_QSPI_FS1M_MAGIC (stock, older) never counts it.
#define OTA_QSPI_FS1M_MAGIC     0x4D31514Du   // "MQ1M"

typedef struct {
  uint32_t magic;   // OTA_DFU_HDR_MAGIC
  uint32_t size;    // bytes of the app at OTA_DFU_BACKUP_ADDR
  uint32_t crc;     // CRC-32 of them
  uint32_t inv;     // ~OTA_DFU_HDR_MAGIC
} ota_dfu_hdr_t;

// Rescue firmware (boards without QSPI flash, mcota3): a small firmware in the last 128 KB before the
// file system that can only log in the admin and take a LoRa OTA image (zero-hop). The bootloader starts
// it instead of the app when the app is not valid, after OTA_BOOT_CRASHES crashes in a row, or on request.
// The app then ends at OTA_RESCUE_START (its LoRa OTA never writes past it).
// Region: the image (up to OTA_RESCUE_MAX), its info block, then one page of settings the app writes for it
// (OTA_RESCUE_CFG_ADDR: identity, admin password, radio; helpers/nrf52/RescueSlot.h), so the rescue firmware
// never touches the file system.
#define OTA_RESCUE_START        0xCD000u
#define OTA_RESCUE_END          0xED000u                  // the file system (InternalFS) starts here
#define OTA_RESCUE_CFG_ADDR     (OTA_RESCUE_END - 0x1000u)
#define OTA_RESCUE_INFO_ADDR    (OTA_RESCUE_CFG_ADDR - 16u)   // ota_rescue_info_t, right before the settings
#define OTA_RESCUE_MAX          (OTA_RESCUE_INFO_ADDR - OTA_RESCUE_START)
#define OTA_RESCUE_MAGIC        0x31515352u               // "RSQ1"

typedef struct {
  uint32_t magic;   // OTA_RESCUE_MAGIC, written last
  uint32_t size;    // bytes from OTA_RESCUE_START
  uint32_t crc;     // CRC-32 of them
  uint32_t inv;     // ~OTA_RESCUE_MAGIC
} ota_rescue_info_t;

// Crash counter in NRF_POWER->GPREGRET2 (kept over every reset but power-on and brown-out). The app and
// the rescue firmware "arm" it at start (OTA_BOOT_ARMED, keeping the count); the app turns it off (0) after
// OTA_BOOT_GOOD_MS up, so only crashes in a row soon after a start count; before a reset they mean to do they
// write OTA_BOOT_DELIBERATE. Companions do not arm it (no rescue firmware, nothing staged to heal from).
// The bootloader counts a start as a crash when the counter is armed and the reset came from the watchdog, a
// CPU lockup or a soft reset (not the reset pin, System OFF, power-on); any other reset disarms it. A
// deliberate reset is no crash, and the bootloader arms the counter (count 0) itself, so the new image is
// guarded from its first instruction and not only from the app's constructor (mcota4; mcota3 leaves
// OTA_BOOT_DELIBERATE as it is: it is no armed value, and the app arms the counter as before).
#define OTA_BOOT_ARMED          0xC0u   // + crashes in a row (0..15)
#define OTA_BOOT_CRASHES        3u      // this many: start the rescue firmware
#define OTA_BOOT_DELIBERATE     0xBDu   // the app or the rescue firmware: a reset it means to do (not a crash)
#define OTA_BOOT_TRY_MAIN       0xBEu   // rescue firmware: start the app once more (one more crash: rescue)
#define OTA_BOOT_RESCUE_NOW     0xBFu   // app (CLI `rescue`): start the rescue firmware
#define OTA_BOOT_GOOD_MS        (10ul * 60ul * 1000ul)

static inline int ota_boot_armed(uint32_t g) { return (g & 0xF0u) == OTA_BOOT_ARMED; }

static inline uint32_t ota_stage_crc32(uint32_t crc, const uint8_t* p, uint32_t len) {
  crc = ~crc;
  while (len--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

static inline uint32_t ota_stage_head_crc(const ota_stage_t* r) {
  return ota_stage_crc32(0, (const uint8_t*) r, (uint32_t)((const uint8_t*) &r->head_crc - (const uint8_t*) r));
}

static inline int ota_stage_valid(const ota_stage_t* r) {
  return r->magic == OTA_STAGE_MAGIC && r->version == OTA_STAGE_VERSION && r->head_crc == ota_stage_head_crc(r);
}

// the slot in use (the last one started, when it is valid), or 0
static inline const ota_stage_t* ota_stage_find(void) {
  const ota_stage_t* found = 0;
  for (uint32_t i = 0; i < OTA_STAGE_SLOTS; i++) {
    const ota_stage_t* r = (const ota_stage_t*)(uintptr_t)(OTA_STAGE_PAGE + OTA_STAGE_FIRST + i * OTA_STAGE_SLOT);
    if (r->magic == 0xFFFFFFFFu) break;   // slots are used in order
    found = ota_stage_valid(r) ? r : 0;   // a half-written record (power cut) ends the older ones too
  }
  return found;
}

// the first slot never written, or 0 when the page is full
static inline ota_stage_t* ota_stage_free_slot(void) {
  for (uint32_t i = 0; i < OTA_STAGE_SLOTS; i++) {
    ota_stage_t* r = (ota_stage_t*)(uintptr_t)(OTA_STAGE_PAGE + OTA_STAGE_FIRST + i * OTA_STAGE_SLOT);
    const uint32_t* w = (const uint32_t*) r;
    int empty = 1;
    for (uint32_t k = 0; k < OTA_STAGE_SLOT / 4; k++) if (w[k] != 0xFFFFFFFFu) { empty = 0; break; }
    if (empty) return r;
  }
  return 0;
}

// trial starts so far: boots (0 = one start; an older bootloader cleared one low bit per start instead)
// plus every boots_extra[] word set, so a record from an older bootloader keeps counting up too
static inline uint32_t ota_stage_boots_used(const ota_stage_t* r) {
  uint32_t n = 0;
  if (r->boots == OTA_STAGE_SET) {
    n = 1;
  } else {
    for (uint32_t b = r->boots; (b & 1u) == 0 && n < 32; b >>= 1) n++;
  }
  for (uint32_t i = 0; i < OTA_STAGE_TRIAL_BOOTS - 1; i++) {
    if (r->boots_extra[i] == OTA_STAGE_SET) n++;
  }
  return n;
}

// the new image runs on trial: not confirmed yet, the bootloader may still go back
static inline int ota_stage_on_trial(const ota_stage_t* r) {
  return (r->flags & OTA_STAGE_BACKUP) && r->installed == OTA_STAGE_SET && r->confirmed == OTA_STAGE_UNSET
         && r->rb_started == OTA_STAGE_UNSET && r->failed == OTA_STAGE_UNSET;
}

// the rescue firmware's info block says it is there (cheap; the bootloader also checks its CRC)
static inline const ota_rescue_info_t* ota_rescue_info(void) {
  const ota_rescue_info_t* i = (const ota_rescue_info_t*)(uintptr_t) OTA_RESCUE_INFO_ADDR;
  return (i->magic == OTA_RESCUE_MAGIC && i->inv == ~OTA_RESCUE_MAGIC && i->size >= 256u && i->size <= OTA_RESCUE_MAX)
         ? i : 0;
}

// Sticky rescue (mcota4): when the bootloader starts the rescue firmware because of crashes (or no valid app) it
// remembers it in flash, so a power cut or the reset pin does not start the broken app again. Eight words at the
// end of the rescue settings page (OTA_RESCUE_CFG_ADDR + 0xFE0, erased = 0xFFFFFFFF; RescueConfig is smaller
// and the repeater's page writes keep these words). A word is written once, with
//   OTA_RESCUE_WANT   the rescue firmware is wanted: start it at every start, whatever the reset
//   OTA_RESCUE_RETRY  the rescue firmware has let the app try once (OTA_BOOT_TRY_MAIN) since: the next try
//                     is OTA_RESCUE_RETRY_LATER_MS, not OTA_RESCUE_RETRY_FIRST_MS
// and cleared by writing 0 over it (a second write of the same word: nWRITE is 2, no erase). The next WANT
// takes the next erased word. Cleared (and the page erased by the app, which gives the words back) when a new
// image is installed (staged install, a LoRa OTA from the rescue firmware, any DFU) or when the app has run
// OTA_BOOT_GOOD_MS after a try. All words used and none active: no stickiness until the app erases them.
// Only valid when the rescue firmware is there (ota_rescue_info()): without it the page is the app's.
#define OTA_RESCUE_WANT_ADDR    (OTA_RESCUE_CFG_ADDR + 0xFE0u)
#define OTA_RESCUE_WANT_WORDS   8u
#define OTA_RESCUE_WANT         0x31575352u   // "RSW1"
#define OTA_RESCUE_RETRY        0x31525352u   // "RSR1"
#define OTA_RESCUE_RETRY_FIRST_MS   (30ul * 60ul * 1000ul)         // the rescue firmware's first try of the app
#define OTA_RESCUE_RETRY_LATER_MS   (6ul * 60ul * 60ul * 1000ul)   // ... and every one after it

static inline volatile uint32_t* ota_rescue_want_word(uint32_t i) {
  return (volatile uint32_t*)(uintptr_t)(OTA_RESCUE_WANT_ADDR + 4u * i);
}

// some word says kind (OTA_RESCUE_WANT, OTA_RESCUE_RETRY)
static inline int ota_rescue_want_has(uint32_t kind) {
  if (!ota_rescue_info()) return 0;
  for (uint32_t i = 0; i < OTA_RESCUE_WANT_WORDS; i++) if (*ota_rescue_want_word(i) == kind) return 1;
  return 0;
}

// some word was written (and not erased): the app erases them when none is active
static inline int ota_rescue_want_dirty(void) {
  if (!ota_rescue_info()) return 0;
  for (uint32_t i = 0; i < OTA_RESCUE_WANT_WORDS; i++) if (*ota_rescue_want_word(i) != 0xFFFFFFFFu) return 1;
  return 0;
}
