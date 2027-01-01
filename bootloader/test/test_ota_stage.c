// Host test of the bootloader's staged install (../ota_stage.c), with power cuts.
//   cc -O1 -I fake -o test_ota_stage test_ota_stage.c ../ota_stage.c && ./test_ota_stage
// The internal flash and the QSPI peripheral's page are mapped at their real addresses (Linux), the
// registers are fakes: every NVMC access may be "the power cut", which longjmps out of the run.

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "fake/nrf.h"
#include "fake/dfu_types.h"
#include "fake/ota_stage.h"

void ota_stage_run(void);
bool ota_stage_boot_rescue(bool app_valid);
void ota_stage_dfu_entry(void);
void ota_stage_dfu_backup(void);
fake_power_t fake_power;

#define FLASH_LO   0x26000u
#define FLASH_HI   0x100000u
#define APP        DFU_BANK_0_REGION_START
#define QSPI_SIZE  0x200000u
#define BACKUP_AT  0x130000u

static fake_nvmc_t nvmc;
static fake_qspi_t qspi;
fake_wdt_t fake_wdt;
static uint8_t* qflash;
static long ops, cut_at = -1;
static jmp_buf cut;
static int failures;
static long qspi_writes, qspi_erases;
static int qspi_asleep;   // the flash in deep power down: ACTIVATE never gets READY until 0xAB

// the flash's SPI pins as qspi_wake() drives them: 0xAB with CSN low wakes it
static uint8_t gpio[64], wake_byte, wake_bits;
void nrf_gpio_cfg_output(uint32_t pin) { (void) pin; }
void nrf_gpio_pin_write(uint32_t pin, uint32_t v) {
  if (pin == 21 && v && !gpio[21] && !gpio[25]) { wake_byte = (uint8_t)(wake_byte << 1 | gpio[20]); wake_bits++; }   // SCK rises
  if (pin == 25 && v && !gpio[25] && wake_bits == 8 && wake_byte == 0xAB) qspi_asleep = 0;                       // CSN rises
  if (pin == 25 && !v) wake_bits = 0;
  gpio[pin] = v ? 1 : 0;
}
void nrf_gpio_pin_set(uint32_t pin) { nrf_gpio_pin_write(pin, 1); }
void nrf_gpio_pin_clear(uint32_t pin) { nrf_gpio_pin_write(pin, 0); }

static uint8_t settings_writes[4096 / 4];   // writes per word on OTA_STAGE_PAGE since last erase

fake_nvmc_t* fake_nvmc(void) {
  if (nvmc.ERASEPAGE) {
    memset((void*)(uintptr_t) nvmc.ERASEPAGE, 0xFF, 4096);
    if (nvmc.ERASEPAGE == OTA_STAGE_PAGE) memset(settings_writes, 0, sizeof(settings_writes));
    nvmc.ERASEPAGE = 0;
  }
  nvmc.READY = 1;
  if (cut_at >= 0 && ops++ == cut_at) longjmp(cut, 1);
  return &nvmc;
}

#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

// Track writes to settings page words whenever mark/flash_word is exercised by comparing snapshot
static uint32_t settings_snap[4096 / 4];
static int word0_limit = 2;   // see no_valid_app(): a failed copy may write word 0 a 3rd time
static void snapshot_settings(void) { memcpy(settings_snap, (const void*)(uintptr_t) OTA_STAGE_PAGE, sizeof(settings_snap)); }
static void check_settings_writes(int max_record_writes) {
  const uint32_t* cur = (const uint32_t*)(uintptr_t) OTA_STAGE_PAGE;
  for (uint32_t i = 0; i < 4096 / 4; i++) {
    if (cur[i] != settings_snap[i]) {
      // only bits 1 -> 0 are valid in NOR flash without erase
      CHECK((cur[i] & ~settings_snap[i]) == 0);
      settings_writes[i]++;
      settings_snap[i] = cur[i];
    }
    CHECK(settings_writes[i] <= (i == 0 ? word0_limit : 2));   // nRF52840 NVMC nWRITE = 2
    if (i >= OTA_STAGE_FIRST / 4) CHECK(settings_writes[i] <= max_record_writes);
  }
}

fake_qspi_t* fake_qspi(void) {
  if (qspi.TASKS_ACTIVATE) { qspi.TASKS_ACTIVATE = 0; if (!qspi_asleep) qspi.EVENTS_READY = 1; }
  if (qspi.CINSTRCONF) {
    uint8_t op = (uint8_t)(qspi.CINSTRCONF & 0xFFu);
    if (op == 0xB9) qspi_asleep = 1;
    qspi.CINSTRCONF = 0;
    qspi.CINSTRDAT0 = 0;
    qspi.EVENTS_READY = 1;
  }
  if (qspi.TASKS_WRITESTART) {   // NOR: only bits 1 -> 0
    qspi.TASKS_WRITESTART = 0;
    qspi_writes++;
    if (qspi.WRITE.DST + qspi.WRITE.CNT <= QSPI_SIZE)
      for (uint32_t i = 0; i < qspi.WRITE.CNT; i++) qflash[qspi.WRITE.DST + i] &= ((const uint8_t*)(uintptr_t) qspi.WRITE.SRC)[i];
    qspi.EVENTS_READY = 1;
    if (cut_at >= 0 && ops++ == cut_at) longjmp(cut, 1);
  }
  if (qspi.TASKS_ERASESTART) {
    qspi.TASKS_ERASESTART = 0;
    qspi_erases++;
    uint32_t n = qspi.ERASE.LEN == 0 ? 0x1000u : 0x10000u;
    if ((qspi.ERASE.PTR & (n - 1)) == 0 && qspi.ERASE.PTR + n <= QSPI_SIZE) memset(qflash + qspi.ERASE.PTR, 0xFF, n);
    qspi.EVENTS_READY = 1;
    if (cut_at >= 0 && ops++ == cut_at) longjmp(cut, 1);
  }
  if (qspi.TASKS_READSTART) {
    qspi.TASKS_READSTART = 0;
    if (qspi.READ.SRC + qspi.READ.CNT <= QSPI_SIZE)
      memcpy((void*)(uintptr_t) qspi.READ.DST, qflash + qspi.READ.SRC, qspi.READ.CNT);
    qspi.EVENTS_READY = 1;
  }
  return &qspi;
}

static uint8_t* mem(uint32_t a) { return (uint8_t*)(uintptr_t) a; }

static void fill(uint8_t* p, uint32_t n, uint32_t seed) {
  for (uint32_t i = 0; i < n; i++) { seed = seed * 1103515245u + 12345u; p[i] = (uint8_t)(seed >> 16); }
}

static uint8_t img_old[300 * 1024], img_new[310 * 1024];

// a node running img_old, with bank_0 valid and a CRC from an earlier DFU
static void reset_node(void) {
  memset(mem(FLASH_LO), 0xFF, FLASH_HI - FLASH_LO);
  memset(qflash, 0xFF, QSPI_SIZE);
  memcpy(mem(APP), img_old, sizeof(img_old));
  uint32_t* s = (uint32_t*) mem(OTA_STAGE_PAGE);
  s[0] = 0xBEEF0001u;   // bank_0 = valid, bank_0_crc = 0xBEEF
  s[1] = 0xFFFF;
  s[2] = sizeof(img_old);
  memset(settings_writes, 0, sizeof(settings_writes));
  settings_writes[0] = 1;
  settings_writes[1] = 1;
  settings_writes[2] = 1;
  snapshot_settings();
  qspi_asleep = 0;
  ops = 0;
  cut_at = -1;
}

static ota_stage_t* write_record(uint32_t flags, uint32_t src) {
  ota_stage_t* r = ota_stage_free_slot();
  ota_stage_t t;
  memset(&t, 0xFF, sizeof(t));
  t.magic = OTA_STAGE_MAGIC;
  t.version = OTA_STAGE_VERSION;
  t.flags = flags;
  t.dst = APP;
  t.src = src;
  t.size = sizeof(img_new);
  t.crc = ota_stage_crc32(0, img_new, sizeof(img_new));
  if (flags & OTA_STAGE_BACKUP) {
    t.backup = BACKUP_AT;
    t.backup_size = sizeof(img_old);
    t.backup_crc = ota_stage_crc32(0, img_old, sizeof(img_old));
  }
  t.head_crc = ota_stage_head_crc(&t);
  memcpy(r, &t, sizeof(t));
  // Record header words were written once (0xFFFFFFFF -> header value)
  uint32_t slot_word = (uint32_t)(((uintptr_t) r - OTA_STAGE_PAGE) / 4);
  for (uint32_t k = 0; k < (uint32_t)((const uint8_t*) &t.started - (const uint8_t*) &t) / 4; k++) {
    settings_writes[slot_word + k] = 1;
  }
  snapshot_settings();
  return r;
}

static void stage_qspi(int backup) {
  memcpy(qflash, img_new, sizeof(img_new));
  if (backup) memcpy(qflash + BACKUP_AT, img_old, sizeof(img_old));
}

static int app_is(const uint8_t* img, uint32_t n) { return memcmp(mem(APP), img, n) == 0; }
static uint32_t settings0(void) { return *(uint32_t*) mem(OTA_STAGE_PAGE); }

// one start of the bootloader; 1 when the power was cut
static int boot(long cut_after) {
  ops = 0;
  cut_at = cut_after;
  if (setjmp(cut)) { cut_at = -1; check_settings_writes(1); return 1; }   // writes before the cut count too
  ota_stage_run();
  cut_at = -1;
  check_settings_writes(1);
  return 0;
}

static long count_ops(void) { long n; cut_at = 1L << 40; ops = 0; ota_stage_run(); n = ops; cut_at = -1; return n; }

static void test_nothing(void) {
  printf("no record\n");
  reset_node();
  boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)));
  CHECK(settings0() == 0xBEEF0001u);
}

static void test_internal(void) {
  printf("internal flash source\n");
  reset_node();
  uint32_t src = APP + 0x50000;
  memcpy(mem(src), img_new, sizeof(img_new));
  memset(mem(src + sizeof(img_new)), 0xAA, 2048);   // whatever follows the image in its last page
  const ota_stage_t* r = write_record(0, src);
  boot(-1);
  CHECK(app_is(img_new, sizeof(img_new)));
  for (int i = 0; i < 2048; i++) CHECK(mem(APP + sizeof(img_new))[i] == 0xFF);
  CHECK(r->installed == OTA_STAGE_SET && r->failed == OTA_STAGE_UNSET);
  CHECK(settings0() == 0x00000001u);   // valid, CRC check off
  boot(-1);   // nothing more: no backup, no trial
  CHECK(app_is(img_new, sizeof(img_new)) && r->boots == OTA_STAGE_UNSET);
}

static void test_bad_source(void) {
  printf("bad source: nothing touched\n");
  reset_node();
  stage_qspi(1);
  qflash[1234] ^= 1;
  const ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)));
  CHECK(r->failed == OTA_STAGE_SET && r->started == OTA_STAGE_UNSET);
  CHECK(settings0() == 0xBEEF0001u);
}

static void test_wrong_dst(void) {
  printf("record for another app start\n");
  reset_node();
  stage_qspi(0);
  ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI, 0);
  memset(r, 0xFF, sizeof(*r));
  ota_stage_t t;
  memset(&t, 0xFF, sizeof(t));
  t.magic = OTA_STAGE_MAGIC; t.version = OTA_STAGE_VERSION; t.flags = OTA_STAGE_SRC_QSPI;
  t.dst = 0x26000; t.src = 0; t.size = sizeof(img_new); t.crc = ota_stage_crc32(0, img_new, sizeof(img_new));
  t.head_crc = ota_stage_head_crc(&t);
  memcpy(r, &t, sizeof(t));
  snapshot_settings();
  boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)) && r->failed == OTA_STAGE_SET);
}

static void test_flash_asleep(void) {
  printf("QSPI flash in deep power down (the app leaves it so)\n");
  reset_node();
  stage_qspi(1);
  const ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  qspi_asleep = 1;
  boot(-1);
  // woken up to read, then put back in deep power down in qspi_end()
  CHECK(qspi_asleep && app_is(img_new, sizeof(img_new)) && r->installed == OTA_STAGE_SET);
}

static void test_trial_and_rollback(void) {
  printf("QSPI: trial starts, then back to the old image\n");
  reset_node();
  stage_qspi(1);
  const ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);   // install + trial boot 1
  CHECK(app_is(img_new, sizeof(img_new)) && r->installed == OTA_STAGE_SET);
  CHECK(ota_stage_boots_used(r) == 1);
  for (uint32_t i = 2; i <= OTA_STAGE_TRIAL_BOOTS; i++) {
    boot(-1);
    CHECK(app_is(img_new, sizeof(img_new)) && ota_stage_boots_used(r) == i);
  }
  boot(-1);   // never confirmed -> rollback after exactly OTA_STAGE_TRIAL_BOOTS starts
  CHECK(app_is(img_old, sizeof(img_old)) && r->rb_done == OTA_STAGE_SET);
  boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)));
  CHECK((settings0() & 0xFFFF) == 1);
}

static void test_confirmed(void) {
  printf("QSPI: confirmed, later `ota rollback`\n");
  reset_node();
  stage_qspi(1);
  ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);   // install + trial boot 1
  CHECK(ota_stage_boots_used(r) == 1);
  r->confirmed = OTA_STAGE_SET;   // the app
  snapshot_settings();
  for (int i = 0; i < 6; i++) boot(-1);
  CHECK(app_is(img_new, sizeof(img_new)) && ota_stage_boots_used(r) == 1 && r->rb_started == OTA_STAGE_UNSET);
  r->rb_request = OTA_STAGE_SET;
  snapshot_settings();
  boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)) && r->rb_done == OTA_STAGE_SET);
}

static void test_half_written_record(void) {
  printf("half-written newer record: the older one is not acted on\n");
  reset_node();
  stage_qspi(1);
  const ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);   // installed, on trial
  ota_stage_t* half = ota_stage_free_slot();
  half->magic = OTA_STAGE_MAGIC;   // power cut right after the first word
  CHECK(ota_stage_find() == 0);
  for (uint32_t i = 0; i <= OTA_STAGE_TRIAL_BOOTS; i++) boot(-1);
  CHECK(app_is(img_new, sizeof(img_new)) && ota_stage_boots_used(r) == 1 && r->rb_started == OTA_STAGE_UNSET);
  const ota_stage_t* next = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);   // the next update
  CHECK(next != half && ota_stage_find() == next);
}

static void test_app_changed(void) {
  printf("QSPI: app flashed another way while on trial\n");
  reset_node();
  stage_qspi(1);
  const ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  mem(APP)[100] ^= 0xFF;   // e.g. SWD
  for (int i = 0; i < 6; i++) boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && r->rb_started == OTA_STAGE_UNSET);
  CHECK(mem(APP)[100] == (img_new[100] ^ 0xFF));
}

static void test_both_sources_bad(void) {
  printf("QSPI: source and backup go bad half way: no app, DFU\n");
  word0_limit = 3;
  reset_node();
  stage_qspi(1);
  ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  long total = count_ops();   // a full install, to cut it half way
  reset_node();
  stage_qspi(1);
  r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  CHECK(boot(total / 2) == 1 && r->started == OTA_STAGE_SET);
  qflash[100] ^= 1;
  qflash[BACKUP_AT + 100] ^= 1;
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET);
  CHECK((settings0() & 0xFFFF) == 0);   // the stock code stays in DFU
  word0_limit = 2;
}

// a power cut at every step of a run (sampled), then normal starts: always ends with the expected app
static void test_power_cuts(const char* name, int qspi_src, int rollback) {
  printf("power cuts: %s\n", name);
  uint32_t flags = qspi_src ? (OTA_STAGE_SRC_QSPI | (rollback ? OTA_STAGE_BACKUP : 0)) : 0;
  uint32_t src = qspi_src ? 0 : APP + 0x50000;
  // how many steps the run under test takes
  reset_node();
  if (qspi_src) stage_qspi(rollback); else memcpy(mem(src), img_new, sizeof(img_new));
  ota_stage_t* r = write_record(flags, src);
  if (rollback) { boot(-1); r->rb_request = OTA_STAGE_SET; }
  long total = count_ops();
  int tested = 0;
  for (long k = 0; k < total; k += (k < 64 ? 1 : 1 + total / 300)) {
    reset_node();
    if (qspi_src) stage_qspi(rollback); else memcpy(mem(src), img_new, sizeof(img_new));
    r = write_record(flags, src);
    if (rollback) { boot(-1); r->rb_request = OTA_STAGE_SET; snapshot_settings(); }
    if (!boot(k)) continue;
    snapshot_settings();
    boot(-1);
    tested++;
    if (rollback) {
      if (!(app_is(img_old, sizeof(img_old)) && r->rb_done == OTA_STAGE_SET)) {
        printf("  FAIL cut at %ld of %ld\n", k, total); failures++; break;
      }
    } else if (r->started == OTA_STAGE_UNSET) {
      if (!app_is(img_old, sizeof(img_old))) { printf("  FAIL cut at %ld: old app changed\n", k); failures++; break; }
    } else if (!(app_is(img_new, sizeof(img_new)) && r->installed == OTA_STAGE_SET && (settings0() & 0xFFFF) == 1)) {
      printf("  FAIL cut at %ld of %ld\n", k, total); failures++; break;
    }
  }
  printf("  %d cuts out of %ld steps\n", tested, total);
}

static ota_stage_t* write_custom_record(uint32_t flags, uint32_t src, uint32_t size, uint32_t crc) {
  ota_stage_t* r = ota_stage_free_slot();
  ota_stage_t t;
  memset(&t, 0xFF, sizeof(t));
  t.magic = OTA_STAGE_MAGIC;
  t.version = OTA_STAGE_VERSION;
  t.flags = flags;
  t.dst = APP;
  t.src = src;
  t.size = size;
  t.crc = crc;
  t.head_crc = ota_stage_head_crc(&t);
  memcpy(r, &t, sizeof(t));
  uint32_t slot_word = (uint32_t)(((uintptr_t) r - OTA_STAGE_PAGE) / 4);
  for (uint32_t k = 0; k < (uint32_t)((const uint8_t*) &t.started - (const uint8_t*) &t) / 4; k++) {
    settings_writes[slot_word + k] = 1;
  }
  snapshot_settings();
  return r;
}

static void test_struct_and_legacy_boots(void) {
  printf("struct size & legacy boots compatibility\n");
  CHECK(sizeof(ota_stage_t) == 128);
  ota_stage_t r;
  memset(&r, 0xFF, sizeof(r));
  CHECK(ota_stage_boots_used(&r) == 0);
  r.boots = 0xFFFFFFFEu;
  CHECK(ota_stage_boots_used(&r) == 1);
  r.boots = 0xFFFFFFFCu;
  CHECK(ota_stage_boots_used(&r) == 2);
  r.boots = 0xFFFFFFF8u;
  CHECK(ota_stage_boots_used(&r) == 3);
  r.boots_extra[0] = 0u;
  CHECK(ota_stage_boots_used(&r) == 4);   // old format + new words both count
  r.boots_extra[0] = 0xFFFFFFFFu;
  r.boots = 0u;
  CHECK(ota_stage_boots_used(&r) == 1);
  r.boots_extra[0] = 0u;
  CHECK(ota_stage_boots_used(&r) == 2);
  r.boots_extra[1] = 0u;
  CHECK(ota_stage_boots_used(&r) == 3);
}

// a record left on trial by an older bootloader (one low bit of boots cleared per start) still ends
// in a rollback after OTA_STAGE_TRIAL_BOOTS starts
static void test_legacy_trial_rollback(void) {
  printf("QSPI: trial record from an older bootloader still rolls back\n");
  reset_node();
  stage_qspi(1);
  ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  memcpy(mem(APP), img_new, sizeof(img_new));
  r->started = OTA_STAGE_SET;
  r->installed = OTA_STAGE_SET;
  r->boots = 0xFFFFFFFEu;   // old format: one trial start
  *(uint32_t*) mem(OTA_STAGE_PAGE) = 0x00000001u;   // CRC check off, as the old install left it
  settings_writes[0] = 2;
  snapshot_settings();
  for (int i = 0; i < 4 && r->rb_done != OTA_STAGE_SET; i++) boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)) && r->rb_done == OTA_STAGE_SET);
}

static void test_overlapping_internal(void) {
  printf("overlapping internal flash source rejected\n");
  reset_node();
  uint32_t src = APP + sizeof(img_old);   // after img_old, but inside [APP, APP + pageUp(sizeof(img_new)))
  memcpy(mem(src), img_new, sizeof(img_new));
  uint32_t crc = ota_stage_crc32(0, img_new, sizeof(img_new));
  const ota_stage_t* r = write_custom_record(0, src, sizeof(img_new), crc);
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && r->started == OTA_STAGE_UNSET);
  CHECK(app_is(img_old, sizeof(img_old)));
  CHECK(settings0() == 0xBEEF0001u);
}

static void test_bounds_overflow_alignment(void) {
  printf("overflowing size/src and unaligned QSPI rejected\n");
  // size overflows uint32_t when added to APP
  reset_node();
  const ota_stage_t* r = write_custom_record(0, APP + 0x50000u, 0xFFFFF000u, 0);
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && app_is(img_old, sizeof(img_old)));

  // internal flash src + size overflows uint32_t
  reset_node();
  r = write_custom_record(0, 0xFFFF0000u, 0x20000u, 0);
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && app_is(img_old, sizeof(img_old)));

  // unaligned internal flash src
  reset_node();
  memcpy(mem(APP + 0x50002u), img_new, sizeof(img_new));
  r = write_custom_record(0, APP + 0x50002u, sizeof(img_new), ota_stage_crc32(0, img_new, sizeof(img_new)));
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && app_is(img_old, sizeof(img_old)));

  // unaligned QSPI src
  reset_node();
  stage_qspi(0);
  r = write_custom_record(OTA_STAGE_SRC_QSPI, 2u, 4096u, 0);
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && app_is(img_old, sizeof(img_old)));

  // QSPI src + len exceeds 2 MB
  reset_node();
  stage_qspi(0);
  r = write_custom_record(OTA_STAGE_SRC_QSPI, QSPI_SIZE - 1024u, 4096u, 0);
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && app_is(img_old, sizeof(img_old)));
}


// ---- self-heal (mcota3): only after OTA_BOOT_CRASHES crashes in a row or with no valid app ----
// one start after a crash with the counter at its limit (ota_stage_run, then the counter); returns "start rescue"
static int crash_boot(long cut_after) {
  fake_power.RESETREAS = POWER_RESETREAS_DOG_Msk;
  fake_power.GPREGRET2 = OTA_BOOT_ARMED + OTA_BOOT_CRASHES - 1;
  ops = 0;
  cut_at = cut_after;
  if (setjmp(cut)) { cut_at = -1; check_settings_writes(1); return -1; }
  ota_stage_run();
  int rescue = ota_stage_boot_rescue((settings0() & 0xFFFFu) != 0);
  cut_at = -1;
  check_settings_writes(1);
  return rescue;
}

// a start after a power cut: the counter is gone
static int cold_boot(void) {
  fake_power.RESETREAS = 0;
  fake_power.GPREGRET2 = 0;
  ota_stage_run();
  return ota_stage_boot_rescue((settings0() & 0xFFFFu) != 0);
}

// ota_stage.c calls this (weak there; main.c clears the double reset magic) before a long flash copy
static int busy_calls;
void ota_stage_busy(void) { busy_calls++; }

static void test_busy_hook(void) {
  printf("double reset guard: ota_stage_busy() before install, rollback and heal, not at a normal start\n");
  reset_node();
  busy_calls = 0;
  boot(-1);
  CHECK(busy_calls == 0);
  stage_qspi(1);
  const ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  busy_calls = 0;
  boot(-1);   // install
  CHECK(busy_calls == 1 && r->installed == OTA_STAGE_SET);
  busy_calls = 0;
  boot(-1);   // a trial start: no copy
  CHECK(busy_calls == 0);
  for (uint32_t i = 0; i < OTA_STAGE_TRIAL_BOOTS; i++) boot(-1);   // ... until the rollback
  CHECK(busy_calls == 1 && r->rb_done == OTA_STAGE_SET);
  // heal: on trial, whole and crashing -> the old one back
  reset_node();
  stage_qspi(1);
  write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  busy_calls = 0;
  fake_power.GPREGRET2 = OTA_BOOT_ARMED + OTA_BOOT_CRASHES - 1;
  crash_boot(-1);
  CHECK(busy_calls >= 1 && app_is(img_old, sizeof(img_old)));
}

static void test_dfu_trial_app_changed(void) {
  printf("DFU trial: app changed another way: normal starts leave the record (no CRC), a crash marks it failed\n");
  reset_node();
  stage_qspi(1);
  const ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP | OTA_STAGE_FROM_DFU, 0);
  boot(-1);
  CHECK(r->installed == OTA_STAGE_SET && ota_stage_on_trial(r));
  mem(APP)[100] ^= 0xFF;   // e.g. SWD
  fake_power.RESETREAS = POWER_RESETREAS_RESETPIN_Msk;
  for (int i = 0; i < 6; i++) boot(-1);
  CHECK(r->failed == OTA_STAGE_UNSET && r->rb_started == OTA_STAGE_UNSET);
  fake_power.RESETREAS = POWER_RESETREAS_DOG_Msk;
  boot(-1);
  fake_power.RESETREAS = 0;
  CHECK(r->failed == OTA_STAGE_SET && r->rb_started == OTA_STAGE_UNSET);
  CHECK(mem(APP)[100] == (img_new[100] ^ 0xFF));
}

static void test_heal_internal(void) {
  printf("self-heal: none from the internal flash (those boards start the rescue firmware)\n");
  reset_node();
  uint32_t src = APP + 0x50000;
  memcpy(mem(src), img_new, sizeof(img_new));
  write_record(0, src);
  boot(-1);
  CHECK(app_is(img_new, sizeof(img_new)));
  mem(APP + 5000)[0] ^= 0x10;   // a bit gone bad
  boot(-1);
  crash_boot(-1);
  CHECK(mem(APP + 5000)[0] == (img_new[5000] ^ 0x10));
}

static void test_heal_qspi(void) {
  printf("self-heal: QSPI, confirmed: damaged -> same image; whole -> left alone, the count stays\n");
  reset_node();
  stage_qspi(1);
  ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  r->confirmed = OTA_STAGE_SET;
  snapshot_settings();
  mem(APP + 200000)[3] ^= 0xFF;
  boot(-1);   // an ordinary start: not checked
  CHECK(mem(APP + 200000)[3] == (uint8_t)(img_new[200003] ^ 0xFF));
  CHECK(crash_boot(-1) == 0 && fake_power.GPREGRET2 == OTA_BOOT_ARMED);
  CHECK(app_is(img_new, sizeof(img_new)) && r->rb_started == OTA_STAGE_UNSET);
  // whole, confirmed, still crashing: never rolled back; the app is just started, the count goes on
  for (int i = 0; i < 3; i++) {
    CHECK(crash_boot(-1) == 0 && fake_power.GPREGRET2 == OTA_BOOT_ARMED + OTA_BOOT_CRASHES);
    CHECK(app_is(img_new, sizeof(img_new)) && r->rb_started == OTA_STAGE_UNSET && r->failed == OTA_STAGE_UNSET);
  }
  fake_power.RESETREAS = POWER_RESETREAS_DOG_Msk;
  fake_power.GPREGRET2 = OTA_BOOT_ARMED + OTA_BOOT_CRASHES;   // the count that was already there: one more
  CHECK(ota_stage_boot_rescue(1) == 0 && fake_power.GPREGRET2 == OTA_BOOT_ARMED + OTA_BOOT_CRASHES + 1);
  CHECK(app_is(img_new, sizeof(img_new)) && r->rb_done == OTA_STAGE_UNSET);

  printf("self-heal: QSPI, on trial (not confirmed): whole and crashing -> the old one back\n");
  reset_node();
  stage_qspi(1);
  r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);   // installed, first trial start used; not confirmed
  CHECK(crash_boot(-1) == 0 && fake_power.GPREGRET2 == OTA_BOOT_ARMED);
  CHECK(app_is(img_old, sizeof(img_old)) && r->rb_done == OTA_STAGE_SET);
  // the old one damaged, crashing: put back whole
  mem(APP + 64)[0] ^= 4;
  crash_boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)));
  // the old one whole and crashing: nothing more to do
  CHECK(crash_boot(-1) == 0 && fake_power.GPREGRET2 == OTA_BOOT_ARMED + OTA_BOOT_CRASHES);
  CHECK(app_is(img_old, sizeof(img_old)));

  printf("self-heal: QSPI, damaged and its source too -> the old image (also when confirmed)\n");
  reset_node();
  stage_qspi(1);
  r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  r->confirmed = OTA_STAGE_SET;
  snapshot_settings();
  qflash[10] ^= 1;
  mem(APP + 1000)[0] ^= 1;
  crash_boot(-1);
  CHECK(app_is(img_old, sizeof(img_old)) && r->rb_done == OTA_STAGE_SET);
  boot(-1);   // and nothing at the next ordinary start
  CHECK(app_is(img_old, sizeof(img_old)));

  printf("self-heal: on trial, whole and crashing, but the backup is damaged: nothing changes, the count stays\n");
  reset_node();
  stage_qspi(1);
  r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  qflash[BACKUP_AT + 20] ^= 1;
  CHECK(crash_boot(-1) == 0 && fake_power.GPREGRET2 == OTA_BOOT_ARMED + OTA_BOOT_CRASHES);
  CHECK(app_is(img_new, sizeof(img_new)) && r->failed == OTA_STAGE_SET);

  printf("self-heal: no valid app (QSPI)\n");
  reset_node();
  stage_qspi(1);
  r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  r->confirmed = OTA_STAGE_SET;
  snapshot_settings();
  memset(mem(APP), 0xFF, 4096);   // no vector table
  CHECK(cold_boot() == 0 && app_is(img_new, sizeof(img_new)));
}

static void test_heal_power_cuts(void) {
  printf("power cuts: self-heal (the next start is a cold one)\n");
  reset_node();
  stage_qspi(1);
  ota_stage_t* r = write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  boot(-1);
  r->confirmed = OTA_STAGE_SET;
  snapshot_settings();
  uint8_t* saved = malloc(FLASH_HI - FLASH_LO);
  memcpy(saved, mem(FLASH_LO), FLASH_HI - FLASH_LO);
  uint8_t snap_w[sizeof(settings_writes)];
  memcpy(snap_w, settings_writes, sizeof(snap_w));
  mem(APP + 100)[0] ^= 1;
  uint8_t* damaged = malloc(sizeof(img_new));
  memcpy(damaged, mem(APP), sizeof(img_new));
  ops = 0;
  crash_boot(1L << 40);
  long total = ops;
  int tested = 0;
  for (long k = 0; k < total; k += 1 + total / 200) {
    memcpy(mem(FLASH_LO), saved, FLASH_HI - FLASH_LO);
    memcpy(settings_writes, snap_w, sizeof(snap_w));
    snapshot_settings();
    mem(APP + 100)[0] ^= 1;
    if (crash_boot(k) != -1) continue;
    snapshot_settings();
    // half copied: the app must not look bootable, unless nothing was written yet (the damaged one is there,
    // it crashes again and is counted) or all of it
    bool whole = app_is(img_new, sizeof(img_new));
    uint32_t v0;
    memcpy(&v0, mem(APP), 4);
    bool untouched = memcmp(mem(APP), damaged, sizeof(img_new)) == 0;
    uint32_t v1;
    memcpy(&v1, mem(APP + 4), 4);
    if (!whole && !untouched && v0 != 0xFFFFFFFFu && v1 != 0xFFFFFFFFu) {
      { uint32_t d = 0; while (d < sizeof(img_new) && mem(APP)[d] == damaged[d]) d++; printf("  v0 %08x first diff %u\n", v0, d); }
      printf("  FAIL cut at %ld of %ld: half an app with its vector table\n", k, total);
      failures++;
      break;
    }
    if (!whole) {
      if (untouched) crash_boot(-1); else cold_boot();
    }
    tested++;
    if (!app_is(img_new, sizeof(img_new))) { printf("  FAIL cut at %ld of %ld\n", k, total); failures++; break; }
  }
  printf("  %d cuts out of %ld steps\n", tested, total);
  free(saved);
  free(damaged);
}

// ---- rescue firmware (mcota3) ----
#define RESCUE_SIZE 90000u
static void put_rescue(int good) {
  uint8_t* p = mem(OTA_RESCUE_START);
  fill(p, RESCUE_SIZE, 3);
  uint32_t v[2] = { 0x20040000u, OTA_RESCUE_START + 0x1235u };
  memcpy(p, v, sizeof(v));
  ota_rescue_info_t i = { OTA_RESCUE_MAGIC, RESCUE_SIZE, ota_stage_crc32(0, p, RESCUE_SIZE), ~OTA_RESCUE_MAGIC };
  memcpy(mem(OTA_RESCUE_INFO_ADDR), &i, sizeof(i));
  if (!good) p[5000] ^= 1;
}

// one start: the reset reason, the counter as the last firmware left it; returns "start rescue"
static int start(uint32_t resetreas, uint32_t g2, int app_valid) {
  fake_power.RESETREAS = resetreas;
  fake_power.GPREGRET2 = g2;
  return ota_stage_boot_rescue(app_valid);
}

// the sticky words (OtaStage.h): the rescue firmware was started because of crashes
static void want_erase(void) { memset(mem(OTA_RESCUE_WANT_ADDR), 0xFF, OTA_RESCUE_WANT_WORDS * 4); }
static uint32_t want_word(uint32_t i) { return *ota_rescue_want_word(i); }

static void test_rescue(void) {
  printf("rescue: crash counter\n");
  reset_node();
  // no rescue firmware: never, but still counted
  CHECK(!start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 3);
  CHECK(!start(0, 0, 0));
  put_rescue(1);
  CHECK(!start(0, 0, 1) && fake_power.GPREGRET2 == 0);                          // power-on
  CHECK(start(0, 0, 0));                                                          // no valid app
  want_erase();   // (this part is about the counter alone: no stickiness, see test_sticky())
  CHECK(!start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 1);
  CHECK(!start(POWER_RESETREAS_LOCKUP_Msk, OTA_BOOT_ARMED + 1, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 2);
  CHECK(start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_ARMED + 2, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 3);
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 3, 1));                   // the rescue firmware crashed too
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 15, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 15);
  want_erase();
  // the reset pin, a wake from System OFF: not crashes, and the count starts again
  CHECK(!start(POWER_RESETREAS_RESETPIN_Msk, OTA_BOOT_ARMED + 2, 1) && fake_power.GPREGRET2 == 0);
  CHECK(!start(POWER_RESETREAS_RESETPIN_Msk | POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1) && fake_power.GPREGRET2 == 0);
  CHECK(!start(POWER_RESETREAS_OFF_Msk, 0x42, 1) && fake_power.GPREGRET2 == 0x42);   // the board's shutdown reason stays
  // not armed (a reset the firmware meant to do): not counted
  CHECK(!start(POWER_RESETREAS_SREQ_Msk, 0, 1) && fake_power.GPREGRET2 == 0);
  // the rescue firmware tries the app again: one more crash and it is back
  CHECK(!start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_TRY_MAIN, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 2);
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1));
  want_erase();
  // CLI `rescue`
  CHECK(start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_RESCUE_NOW, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 3);
  CHECK(!ota_rescue_want_dirty());   // asked for by hand: not sticky
  // a damaged rescue firmware is never started
  put_rescue(0);
  CHECK(!start(0, 0, 0));
  CHECK(!start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1));
  CHECK(!start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_RESCUE_NOW, 1));
}

// the counter as mcota3 kept it (before OTA_BOOT_DELIBERATE): what an old bootloader does with a value
static uint32_t mcota3_counter(uint32_t g, uint32_t rr) {
  if (g == OTA_BOOT_TRY_MAIN) return OTA_BOOT_ARMED + OTA_BOOT_CRASHES - 1;
  if (g == OTA_BOOT_RESCUE_NOW) return OTA_BOOT_ARMED + OTA_BOOT_CRASHES;
  if (ota_boot_armed(g)) {
    uint32_t crash = POWER_RESETREAS_DOG_Msk | POWER_RESETREAS_LOCKUP_Msk | POWER_RESETREAS_SREQ_Msk;
    if ((rr & crash) && (rr & ~crash) == 0) return (g & 0x0Fu) < 0x0Fu ? g + 1 : g;
    return 0;
  }
  return g;
}

static void test_deliberate(void) {
  printf("deliberate reset token: not a crash, armed with count 0; mcota3 ignores it\n");
  reset_node();
  put_rescue(1);
  uint32_t reasons[] = { 0, POWER_RESETREAS_SREQ_Msk, POWER_RESETREAS_DOG_Msk, POWER_RESETREAS_LOCKUP_Msk,
                         POWER_RESETREAS_RESETPIN_Msk, POWER_RESETREAS_OFF_Msk };
  for (unsigned i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
    CHECK(!start(reasons[i], OTA_BOOT_DELIBERATE, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED);
    CHECK(mcota3_counter(OTA_BOOT_DELIBERATE, reasons[i]) == OTA_BOOT_DELIBERATE);   // an old bootloader leaves it
  }
  CHECK(!ota_boot_armed(OTA_BOOT_DELIBERATE) && OTA_BOOT_DELIBERATE != OTA_BOOT_TRY_MAIN
        && OTA_BOOT_DELIBERATE != OTA_BOOT_RESCUE_NOW);
  // the new image crashes right away, before the app armed anything: counted from the first crash
  CHECK(!start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_DELIBERATE, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED);
  CHECK(!start(POWER_RESETREAS_DOG_Msk, fake_power.GPREGRET2, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 1);
  CHECK(!start(POWER_RESETREAS_DOG_Msk, fake_power.GPREGRET2, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 2);
  CHECK(start(POWER_RESETREAS_DOG_Msk, fake_power.GPREGRET2, 1));
  // with no valid app it is still the rescue firmware
  CHECK(start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_DELIBERATE, 0));
}

static void want_snapshot_check(uint32_t* snap) {   // a word only goes 1 -> 0 (no erase), 2 writes at most
  for (uint32_t i = 0; i < OTA_RESCUE_WANT_WORDS; i++) {
    uint32_t v = want_word(i);
    CHECK((v & ~snap[i]) == 0);
    CHECK(v == 0xFFFFFFFFu || v == OTA_RESCUE_WANT || v == OTA_RESCUE_RETRY || v == 0);
    snap[i] = v;
  }
}

static int want_count(uint32_t kind) {
  int n = 0;
  for (uint32_t i = 0; i < OTA_RESCUE_WANT_WORDS; i++) n += want_word(i) == kind;
  return n;
}

static void test_sticky(void) {
  printf("sticky rescue: crashes -> rescue stays over power cuts and the reset pin\n");
  reset_node();
  put_rescue(1);
  uint32_t snap[OTA_RESCUE_WANT_WORDS];
  memset(snap, 0xFF, sizeof(snap));
  CHECK(!ota_rescue_want_dirty());
  CHECK(!start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 1, 1) && !ota_rescue_want_dirty());   // 2 crashes: not yet
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1));
  CHECK(want_count(OTA_RESCUE_WANT) == 1 && want_count(OTA_RESCUE_RETRY) == 0);
  want_snapshot_check(snap);
  CHECK(start(0, 0, 1) && fake_power.GPREGRET2 == 0);                                  // power cut: still the rescue
  CHECK(start(POWER_RESETREAS_RESETPIN_Msk, 0, 1));                                    // the reset pin
  CHECK(start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_DELIBERATE, 1));                      // a deliberate reset
  CHECK(start(POWER_RESETREAS_OFF_Msk, 0x42, 1));                                      // a wake from System OFF
  CHECK(want_count(OTA_RESCUE_WANT) == 1);                                             // written once
  want_snapshot_check(snap);

  printf("sticky rescue: the rescue firmware's try of the app, then a late one\n");
  CHECK(!start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_TRY_MAIN, 1) && fake_power.GPREGRET2 == OTA_BOOT_ARMED + 2);
  CHECK(want_count(OTA_RESCUE_WANT) == 1 && want_count(OTA_RESCUE_RETRY) == 1);        // the step is remembered
  want_snapshot_check(snap);
  CHECK(start(0, 0, 1));                                                               // power cut while it tries: rescue
  CHECK(!start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_TRY_MAIN, 1));
  CHECK(want_count(OTA_RESCUE_RETRY) == 1);                                            // not written again
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1));                        // the app crashed again
  CHECK(want_count(OTA_RESCUE_WANT) == 1 && want_count(OTA_RESCUE_RETRY) == 1);        // (no new word: still sticky)
  want_snapshot_check(snap);

  printf("sticky rescue: cleared by a DFU (not with the app's SoftDevice running)\n");
  fake_power.GPREGRET = 0xB1;
  fake_power.GPREGRET2 = 0;
  ota_stage_dfu_entry();
  CHECK(want_count(OTA_RESCUE_WANT) == 1);
  fake_power.GPREGRET = 0x57;   // UF2 (a 1200 baud touch)
  ota_stage_dfu_entry();
  CHECK(want_count(OTA_RESCUE_WANT) == 0 && want_count(OTA_RESCUE_RETRY) == 0 && ota_rescue_want_dirty());
  want_snapshot_check(snap);
  CHECK(!start(0, 0, 1));                                                              // the app starts
  fake_power.GPREGRET = 0;

  printf("sticky rescue: cleared by a staged install (a cut in the install keeps it until it is done)\n");
  want_erase();
  memset(snap, 0xFF, sizeof(snap));
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1) && want_count(OTA_RESCUE_WANT) == 1);
  uint8_t* saved = malloc(FLASH_HI - FLASH_LO);
  memcpy(saved, mem(FLASH_LO), FLASH_HI - FLASH_LO);
  uint8_t snap_w[sizeof(settings_writes)];
  memcpy(snap_w, settings_writes, sizeof(snap_w));
  stage_qspi(0);
  write_record(OTA_STAGE_SRC_QSPI, 0);
  snapshot_settings();
  uint8_t* withrec = malloc(FLASH_HI - FLASH_LO);
  memcpy(withrec, mem(FLASH_LO), FLASH_HI - FLASH_LO);
  memcpy(snap_w, settings_writes, sizeof(snap_w));
  long total = count_ops();
  int tested = 0;
  for (long k = 0; k < total; k += 1 + total / 120) {
    memcpy(mem(FLASH_LO), withrec, FLASH_HI - FLASH_LO);
    memcpy(settings_writes, snap_w, sizeof(snap_w));
    snapshot_settings();
    memset(snap, 0xFF, sizeof(snap));
    snap[0] = OTA_RESCUE_WANT;
    boot(k);
    want_snapshot_check(snap);
    bool done = want_count(OTA_RESCUE_WANT) == 0;
    boot(-1);   // the next start finishes it
    want_snapshot_check(snap);
    CHECK(app_is(img_new, sizeof(img_new)) && want_count(OTA_RESCUE_WANT) == 0);
    CHECK(!start(0, 0, 1));
    (void) done;
    tested++;
  }
  printf("  %d cuts out of %ld steps\n", tested, total);
  free(saved);
  free(withrec);

  printf("sticky rescue: not for `rescue`, not with a damaged rescue firmware, not when every word is used\n");
  reset_node();
  put_rescue(1);
  CHECK(start(POWER_RESETREAS_SREQ_Msk, OTA_BOOT_RESCUE_NOW, 1) && !ota_rescue_want_dirty());
  CHECK(!start(0, 0, 1));
  put_rescue(0);
  CHECK(!start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1) && !ota_rescue_want_dirty());
  put_rescue(1);
  for (uint32_t i = 0; i < OTA_RESCUE_WANT_WORDS; i++) *ota_rescue_want_word(i) = 0;   // used up
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1));
  CHECK(want_count(OTA_RESCUE_WANT) == 0);
  CHECK(!start(0, 0, 1));   // as before: a power cut starts the app
  want_erase();             // the app erased them
  CHECK(start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1) && want_count(OTA_RESCUE_WANT) == 1);

  printf("sticky rescue: no rescue firmware: the page is the app's, never read as a flag\n");
  reset_node();
  *ota_rescue_want_word(0) = OTA_RESCUE_WANT;
  CHECK(!start(0, 0, 1) && !ota_rescue_want_has(OTA_RESCUE_WANT));
  CHECK(!start(POWER_RESETREAS_DOG_Msk, OTA_BOOT_ARMED + 2, 1));
  want_erase();

  printf("sticky rescue: a power cut while the flag is written\n");
  reset_node();
  put_rescue(1);
  fake_power.RESETREAS = POWER_RESETREAS_DOG_Msk;
  fake_power.GPREGRET2 = OTA_BOOT_ARMED + 2;
  ops = 0; cut_at = 1L << 40;
  ota_stage_boot_rescue(1);
  long n = ops;
  want_erase();
  for (long k = 0; k <= n; k++) {
    want_erase();
    fake_power.RESETREAS = POWER_RESETREAS_DOG_Msk;
    fake_power.GPREGRET2 = OTA_BOOT_ARMED + 2;
    ops = 0; cut_at = k;
    if (setjmp(cut) == 0) ota_stage_boot_rescue(1);
    cut_at = -1;
    uint32_t w = want_word(0);
    CHECK(w == 0xFFFFFFFFu || w == OTA_RESCUE_WANT);   // a word is written whole or not at all here
    int r2 = start(0, 0, 1);                           // the power cut: the rescue firmware iff the flag got there
    CHECK(r2 == (w == OTA_RESCUE_WANT));
  }
  want_erase();
}

static void test_dfu_entry(void) {
  printf("DFU asked for by the app: an armed counter and the deliberate token are cleared, other values stay\n");
  fake_power.GPREGRET = 0xB1;   // the app's SoftDevice up: nothing touched
  fake_power.GPREGRET2 = OTA_BOOT_ARMED + 1;
  ota_stage_dfu_entry();
  CHECK(fake_power.GPREGRET2 == OTA_BOOT_ARMED + 1);
  fake_power.GPREGRET = 0x57;
  for (uint32_t g = 0; g < 256; g++) {
    fake_power.GPREGRET2 = g;
    ota_stage_dfu_entry();
    uint32_t want = ota_boot_armed(g) || g == OTA_BOOT_DELIBERATE ? 0 : g;
    if (fake_power.GPREGRET2 != want) { printf("  FAIL GPREGRET2 %02x -> %02x\n", (unsigned) g, (unsigned) fake_power.GPREGRET2); failures++; }
  }
  // the start after such a DFU is no crash
  reset_node();
  put_rescue(1);
  fake_power.GPREGRET2 = OTA_BOOT_ARMED + 2;
  ota_stage_dfu_entry();
  CHECK(!start(POWER_RESETREAS_SREQ_Msk, fake_power.GPREGRET2, 1) && fake_power.GPREGRET2 == 0);
}

static void test_rescue_limits_app(void) {
  printf("rescue: a staged image may not run over it\n");
  reset_node();
  put_rescue(1);
  uint32_t big = OTA_RESCUE_START - APP + 4096;
  const ota_stage_t* r = write_custom_record(OTA_STAGE_SRC_QSPI, 0, big, 0);
  boot(-1);
  CHECK(r->failed == OTA_STAGE_SET && r->started == OTA_STAGE_UNSET && app_is(img_old, sizeof(img_old)));
}


// a BLE/USB DFU as the stock code does it: the settings page erased, the new image over the app (and the rest erased)
static void fake_dfu(const uint8_t* img, uint32_t n) {
  memset(mem(OTA_STAGE_PAGE), 0xFF, 4096);
  memset(settings_writes, 0, sizeof(settings_writes));
  memset(mem(APP), 0xFF, OTA_RESCUE_END - APP);
  memcpy(mem(APP), img, n);
  uint32_t* st = (uint32_t*) mem(OTA_STAGE_PAGE);
  st[0] = 0x00000001u;   // bank_0 valid, no CRC
  st[2] = n;
  settings_writes[0] = settings_writes[2] = 1;
  snapshot_settings();
}

static const ota_dfu_hdr_t* qhdr(void) {
  const ota_dfu_hdr_t* h = (const ota_dfu_hdr_t*)(qflash + OTA_DFU_HDR_ADDR);
  return h->magic == OTA_DFU_HDR_MAGIC && h->inv == ~OTA_DFU_HDR_MAGIC ? h : NULL;
}

static void boot_once(uint32_t resetreas) {
  fake_power.RESETREAS = resetreas;
  ota_stage_run();
  ota_stage_boot_rescue(true);
  check_settings_writes(2);
  fake_power.RESETREAS = 0;
}

static void test_dfu_backup(void) {
  printf("DFU backup: none for a serial DFU (the 1200 baud touch)\n");
  reset_node();
  fake_power.GPREGRET = 0x4E;
  ota_stage_dfu_backup();
  fake_power.GPREGRET = 0;
  CHECK(qhdr() == NULL);

  printf("DFU backup: copy before the DFU, the new image on trial, only crashes count, then back\n");
  reset_node();
  ota_stage_dfu_backup();
  const ota_dfu_hdr_t* h = qhdr();
  CHECK(h && h->size == sizeof(img_old) && h->crc == ota_stage_crc32(0, img_old, sizeof(img_old)));
  CHECK(memcmp(qflash + OTA_DFU_BACKUP_ADDR, img_old, sizeof(img_old)) == 0);
  long e = qspi_erases, w = qspi_writes;
  ota_stage_dfu_backup();   // the same app again (a double reset, then BLE): nothing written
  CHECK(qspi_erases == e && qspi_writes == w);
  CHECK(qspi_asleep);

  fake_dfu(img_new, sizeof(img_new));
  boot_once(POWER_RESETREAS_SREQ_Msk);   // the reset the DFU ends with
  const ota_stage_t* r = ota_stage_find();
  CHECK(r && (r->flags & OTA_STAGE_FROM_DFU) && ota_stage_on_trial(r) && ota_stage_boots_used(r) == 1);
  CHECK(r && r->size == sizeof(img_new) && r->backup == OTA_DFU_BACKUP_ADDR && r->backup_size == sizeof(img_old));
  boot_once(POWER_RESETREAS_RESETPIN_Msk);   // switched off and on: no crash
  boot_once(0);
  CHECK(r && ota_stage_boots_used(r) == 1 && app_is(img_new, sizeof(img_new)));
  boot_once(POWER_RESETREAS_DOG_Msk);
  boot_once(POWER_RESETREAS_LOCKUP_Msk);
  CHECK(r && ota_stage_boots_used(r) == 3 && app_is(img_new, sizeof(img_new)));
  boot_once(POWER_RESETREAS_DOG_Msk);
  CHECK(r && r->rb_done == OTA_STAGE_SET && app_is(img_old, sizeof(img_old)));

  printf("DFU backup: confirmed by the app, kept\n");
  reset_node();
  ota_stage_dfu_backup();
  fake_dfu(img_new, sizeof(img_new));
  boot_once(POWER_RESETREAS_SREQ_Msk);
  r = ota_stage_find();
  CHECK(r != NULL);
  if (r) ((ota_stage_t*) r)->confirmed = OTA_STAGE_SET;   // the app
  for (int i = 0; i < 5; i++) boot_once(POWER_RESETREAS_DOG_Msk);
  CHECK(app_is(img_new, sizeof(img_new)) && r && r->rb_done == OTA_STAGE_UNSET);

  printf("DFU backup: no new image (the DFU timed out): a confirmed record, no trial\n");
  reset_node();
  ota_stage_dfu_backup();
  memset(mem(OTA_STAGE_PAGE), 0xFF, 4096);   // only the page (as a cancelled DFU may)
  memset(settings_writes, 0, sizeof(settings_writes));
  snapshot_settings();
  boot_once(POWER_RESETREAS_SREQ_Msk);
  r = ota_stage_find();
  CHECK(r && r->confirmed == OTA_STAGE_SET && !ota_stage_on_trial(r));
  boot_once(POWER_RESETREAS_SREQ_Msk);   // written once
  CHECK(ota_stage_find() == r && ota_stage_free_slot() == (ota_stage_t*)(uintptr_t)(OTA_STAGE_PAGE + OTA_STAGE_FIRST + OTA_STAGE_SLOT));
}

static void test_dfu_backup_stock_app(void) {
  printf("DFU backup: a firmware that cannot confirm gets a confirmed record; one that may keep files in the QSPI flash none\n");
  static uint8_t stock[200 * 1024];
  fill(stock, sizeof(stock), 7);
  memcpy(stock, img_new, 8);   // the vector table
  for (uint32_t i = 0; i + 4 <= sizeof(stock); i += 4) {
    uint32_t v = *(uint32_t*)(stock + i);
    if (v == OTA_STAGE_MAGIC || v == OTA_QSPI_FREE_MAGIC) stock[i] ^= 1;
  }
  uint32_t qfree = OTA_QSPI_FREE_MAGIC;
  memcpy(stock + 68, &qfree, 4);   // leaves the QSPI flash alone, but does not read the records
  reset_node();
  ota_stage_dfu_backup();
  fake_dfu(stock, sizeof(stock));
  boot_once(POWER_RESETREAS_SREQ_Msk);
  const ota_stage_t* r = ota_stage_find();
  CHECK(r && r->confirmed == OTA_STAGE_SET);
  for (int i = 0; i < 5; i++) boot_once(POWER_RESETREAS_DOG_Msk);
  CHECK(app_is(stock, sizeof(stock)));

  printf("DFU backup: a companion with its files in the first MB (OTA_QSPI_FS1M_MAGIC + signature)\n");
  {
    static uint8_t comp[220 * 1024];
    fill(comp, sizeof(comp), 11);
    memcpy(comp, img_new, 64);
    uint32_t w[2] = { OTA_STAGE_MAGIC, OTA_QSPI_FS1M_MAGIC };
    memcpy(comp + 64, w, 8);
    reset_node();
    fake_dfu(comp, sizeof(comp));
    memset(qflash, 0x5A, 0x100000);   // its files
    ota_stage_dfu_backup();           // no signature yet: nothing
    CHECK(qhdr() == NULL && !qspi_asleep);
    uint32_t sig[2] = { OTA_QSPI_FREE_MAGIC, ~OTA_QSPI_FREE_MAGIC };
    memcpy(qflash + OTA_QSPI_SIG_ADDR, sig, 8);
    ota_stage_dfu_backup();
    const ota_dfu_hdr_t* h = qhdr();
    CHECK(h && h->size == sizeof(comp) && !qspi_asleep && qflash[0] == 0x5A && qflash[0xFFFFF] == 0x5A);
    CHECK(memcmp(qflash + OTA_QSPI_SIG_ADDR, sig, 8) == 0);
    comp[100] ^= 1;   // a new build of it
    fake_dfu(comp, sizeof(comp));
    boot_once(POWER_RESETREAS_SREQ_Msk);
    const ota_stage_t* r = ota_stage_find();
    CHECK(r && ota_stage_on_trial(r) && !qspi_asleep);
  }

  stock[68] ^= 1;   // now its files may be in the QSPI flash: no record, the flash not even woken
  reset_node();
  ota_stage_dfu_backup();
  fake_dfu(stock, sizeof(stock));
  qspi_asleep = 1;
  boot_once(POWER_RESETREAS_SREQ_Msk);
  CHECK(ota_stage_find() == NULL && qspi_asleep);
  qspi_asleep = 0;

  printf("DFU backup: never from an app without OTA_QSPI_FREE_MAGIC (its files may be in the QSPI flash)\n");
  fake_dfu(stock, sizeof(stock));
  memset(qflash, 0x5A, QSPI_SIZE);   // its files
  long e = qspi_erases, w = qspi_writes;
  ota_stage_dfu_backup();
  CHECK(qspi_erases == e && qspi_writes == w && qflash[OTA_DFU_BACKUP_ADDR] == 0x5A && qflash[OTA_DFU_HDR_ADDR] == 0x5A);
}

static void test_dfu_backup_on_trial(void) {
  printf("DFU backup: a DFU while a LoRa OTA image runs on trial keeps the image before it\n");
  reset_node();
  stage_qspi(1);
  write_record(OTA_STAGE_SRC_QSPI | OTA_STAGE_BACKUP, 0);
  ota_stage_run();   // installs img_new, on trial
  check_settings_writes(2);
  CHECK(app_is(img_new, sizeof(img_new)));
  ota_stage_dfu_backup();
  const ota_dfu_hdr_t* h = qhdr();
  CHECK(h && h->size == sizeof(img_old) && h->crc == ota_stage_crc32(0, img_old, sizeof(img_old)));
  CHECK(memcmp(qflash + OTA_DFU_BACKUP_ADDR, img_old, sizeof(img_old)) == 0);
  static uint8_t third[250 * 1024];
  fill(third, sizeof(third), 9);
  memcpy(third, img_new, 8);
  memcpy(third + 64, img_new + 64, 8);   // knows the records, leaves the QSPI backup alone
  fake_dfu(third, sizeof(third));
  boot_once(POWER_RESETREAS_SREQ_Msk);
  for (int i = 0; i < 3; i++) boot_once(POWER_RESETREAS_DOG_Msk);
  CHECK(app_is(img_old, sizeof(img_old)));
}

static void test_dfu_backup_power_cuts(void) {
  printf("DFU backup: a power cut anywhere in the copy leaves no header (no record after the DFU)\n");
  int bad = 0;
  for (long at = 0; at < 400; at += 7) {
    reset_node();
    ota_stage_dfu_backup();   // a good backup of img_old first
    fake_dfu(img_new, sizeof(img_new));
    boot_once(POWER_RESETREAS_SREQ_Msk);
    const ota_stage_t* r = ota_stage_find();
    if (r) ((ota_stage_t*) r)->confirmed = OTA_STAGE_SET;   // the app
    ops = 0;
    cut_at = at;
    if (setjmp(cut) == 0) ota_stage_dfu_backup();   // now img_new over it, cut somewhere
    cut_at = -1;
    const ota_dfu_hdr_t* h = qhdr();
    // either the old header and copy, none, or the new ones: never a header that does not match the copy
    if (h && (h->size > QSPI_SIZE || ota_stage_crc32(0, qflash + OTA_DFU_BACKUP_ADDR, h->size) != h->crc)) bad++;
  }
  CHECK(bad == 0);
}

int main(void) {
  void* f = mmap((void*)(uintptr_t) FLASH_LO, FLASH_HI - FLASH_LO, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  void* q = mmap((void*) 0x40029000ul, 4096, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);   // anomaly 122 registers
  if (f != (void*)(uintptr_t) FLASH_LO || q != (void*) 0x40029000ul) { perror("mmap"); return 2; }
  qflash = malloc(QSPI_SIZE);
  fill(img_old, sizeof(img_old), 1);
  fill(img_new, sizeof(img_new), 2);
  // a vector table that looks like one (initial SP, reset handler in the app): the bootloader checks it
  uint32_t vec[2] = { 0x20040000u, APP + 0x101u };
  memcpy(img_old, vec, sizeof(vec));
  memcpy(img_new, vec, sizeof(vec));
  uint32_t magic = OTA_STAGE_MAGIC, qfree = OTA_QSPI_FREE_MAGIC;   // our firmware has both in its code
  memcpy(img_new + 64, &magic, 4);
  memcpy(img_new + 68, &qfree, 4);
  memcpy(img_old + 64, &magic, 4);
  memcpy(img_old + 68, &qfree, 4);

  test_nothing();
  test_internal();
  test_bad_source();
  test_wrong_dst();
  test_flash_asleep();
  test_trial_and_rollback();
  test_confirmed();
  test_half_written_record();
  test_app_changed();
  test_both_sources_bad();
  test_struct_and_legacy_boots();
  test_legacy_trial_rollback();
  test_overlapping_internal();
  test_bounds_overflow_alignment();
  test_heal_internal();
  test_heal_qspi();
  test_heal_power_cuts();
  test_busy_hook();
  test_dfu_trial_app_changed();
  test_rescue();
  test_rescue_limits_app();
  test_deliberate();
  test_sticky();
  test_dfu_entry();
  test_dfu_backup();
  test_dfu_backup_stock_app();
  test_dfu_backup_on_trial();
  test_dfu_backup_power_cuts();
  test_power_cuts("install from internal flash", 0, 0);
  test_power_cuts("install from QSPI", 1, 0);
  test_power_cuts("rollback from QSPI", 1, 1);

  printf(failures ? "%d FAILED\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
