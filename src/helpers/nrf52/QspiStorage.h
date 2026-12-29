#pragma once

// The external QSPI flash of boards like the Xiao nRF52840 (2 MB): raw sectors for the repeater.
//   0x000000 - 0x0CFFFF  LoRa OTA: the new image (the internal flash then needs no room for it)
//   0x0D0000 - 0x11FFFF  mailbox: a ring of 16 KB slots, each save goes to the next (wear spread, and
//                        a power cut mid-save keeps the slot before)
//   0x120000 - 0x12BFFF  telemetry history: a ring of 8 KB slots (QspiRing.h), not in the internal flash
//   0x12C000 - 0x12FFFF  safe copy of the identity and the settings files (2 slots of 8 KB): put back by
//                        the start and by `fs repair` when the internal flash lost them
//   0x130000 - 0x1FDFFF  LoRa OTA (and our bootloader before a BLE/USB DFU): the image that ran before
//                        (rollback by our bootloader, see OtaStage.h)
//   0x1FE000 - 0x1FEFFF  (a companion's signature, OTA_QSPI_SIG_ADDR: never written by a repeater)
//   0x1FF000 - 0x1FFFFF  our bootloader: the header of a DFU backup (OTA_DFU_HDR_ADDR)
// Both images get 824 KB or more, more than the whole app area (792 KB), so rollback never has to be skipped.
// Before 2026-12-29 the mailbox had 24 slots (up to 0x12FFFF): its newest slot may still be one of the
// last 4, so a load looks at all 24 (QSPI_MAILBOX_SLOTS_OLD) and moves it into the ring.
// Before 2026-10-22: 1 MB / 512 KB / 512 KB. A record written then keeps its own backup address, and
// old mailbox slots that now fall in the ring still load (each has its magic and CRC).
// The peripheral is turned on for each use and off again after a short idle time: it draws current.

#include <Arduino.h>
#ifndef NRFX_QSPI_DEFAULT_CONFIG_IRQ_PRIORITY
  #define NRFX_QSPI_DEFAULT_CONFIG_IRQ_PRIORITY 6   // unused: no handler, the calls block
#endif
#include <nrfx_qspi.h>

#define QSPI_OTA_ADDR        0x000000
#define QSPI_OTA_SIZE        0x0D0000
#define QSPI_MAILBOX_ADDR    0x0D0000
#define QSPI_MAILBOX_SLOT    0x4000
#define QSPI_MAILBOX_SLOTS   20
#define QSPI_MAILBOX_SLOTS_OLD 24   // up to 2026-12-29
#define QSPI_HISTORY_ADDR    0x120000
#define QSPI_HISTORY_SLOT    0x2000
#define QSPI_HISTORY_SLOTS   6
#define QSPI_SAFE_ADDR       0x12C000
#define QSPI_SAFE_SLOT       0x2000
#define QSPI_SAFE_SLOTS      2
#define QSPI_BACKUP_ADDR     0x130000
#define QSPI_BACKUP_SIZE     0x0CE000   // up to the companion signature and DFU header (OtaStage.h)
#define QSPI_SECTOR          4096
#define QSPI_IDLE_OFF_MS     2000

class QspiStorage {
  bool _on, _ok, _hold;
  unsigned long _used;
  uint8_t _stage;      // where the last probe failed: 0 none, 1 init, 2 ID read, 3 bad ID, 4 QE bit not set
  int _err;            // its nrfx error, counted from NRFX_ERROR_BASE_NUM (5 = timeout)
  uint8_t _id[3];      // the JEDEC ID read by the last begin() (85 60 15 = P25Q16H)
  uint32_t _buf[64];   // word aligned bounce buffer: the DMA wants RAM, words and 4 byte addresses

  // off() leaves the flash in deep power down, where it ignores everything but 0xAB: also the status
  // reads the QSPI peripheral makes on ACTIVATE, so nrfx_qspi_init() would time out (after a restart
  // too: "qspi none"). 0xAB goes out by hand on the pins first (SPI mode 0, WP and HOLD high).
  static void wake() {
    uint32_t sck = g_ADigitalPinMap[PIN_QSPI_SCK], cs = g_ADigitalPinMap[PIN_QSPI_CS];
    uint32_t io0 = g_ADigitalPinMap[PIN_QSPI_IO0];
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
    delayMicroseconds(50);   // tRES1: well under 50 us
  }

  // ---- by hand on the pins, without the QSPI peripheral (diagnostics, `qspi` command) ----
  static void bbByte(uint32_t sck, uint32_t io0, uint8_t v) {
    for (int b = 7; b >= 0; b--) {
      nrf_gpio_pin_write(io0, (v >> b) & 1);
      delayMicroseconds(1);
      nrf_gpio_pin_set(sck);
      delayMicroseconds(1);
      nrf_gpio_pin_clear(sck);
    }
  }
  static uint8_t bbRead(uint32_t sck, uint32_t io1) {
    uint8_t v = 0;
    for (int b = 7; b >= 0; b--) {
      nrf_gpio_pin_set(sck);
      delayMicroseconds(1);
      v = (v << 1) | (nrf_gpio_pin_read(io1) & 1);
      nrf_gpio_pin_clear(sck);
      delayMicroseconds(1);
    }
    return v;
  }

public:
  // Asks the chip by hand: IO1 with pull up / pull down (0 with pull up = something holds the line low),
  // then 0xAB (out of deep power down), 0xFF x2 (ends a continuous read mode), reset 0x66 0x99,
  // 0xAB again (answers the device ID),
  // JEDEC 0x9F and 0x90 (maker + device). Out: "pu=1 pd=0 ab=14 9f=856015 90=8514". The pins are left as
  // inputs; the QSPI peripheral takes them again on its next init. Not while the flash is in use.
  void bitbangProbe(char* out, size_t len) {
    if (_on) off();
    uint32_t sck = g_ADigitalPinMap[PIN_QSPI_SCK], cs = g_ADigitalPinMap[PIN_QSPI_CS];
    uint32_t io0 = g_ADigitalPinMap[PIN_QSPI_IO0], io1 = g_ADigitalPinMap[PIN_QSPI_IO1];
    uint32_t io2 = g_ADigitalPinMap[PIN_QSPI_IO2], io3 = g_ADigitalPinMap[PIN_QSPI_IO3];
    nrf_gpio_pin_set(cs);   nrf_gpio_cfg_output(cs);
    nrf_gpio_pin_clear(sck); nrf_gpio_cfg_output(sck);
    nrf_gpio_pin_set(io0);  nrf_gpio_cfg_output(io0);
    nrf_gpio_pin_set(io2);  nrf_gpio_cfg_output(io2);   // WP high
    nrf_gpio_pin_set(io3);  nrf_gpio_cfg_output(io3);   // HOLD high
    nrf_gpio_cfg_input(io1, NRF_GPIO_PIN_PULLUP);   delayMicroseconds(100);
    int pu = nrf_gpio_pin_read(io1);
    nrf_gpio_cfg_input(io1, NRF_GPIO_PIN_PULLDOWN); delayMicroseconds(100);
    int pd = nrf_gpio_pin_read(io1);
    auto cmd = [&](const uint8_t* c, int n) {
      nrf_gpio_pin_clear(cs); delayMicroseconds(1);
      for (int i = 0; i < n; i++) bbByte(sck, io0, c[i]);
    };
    auto end = [&]() { nrf_gpio_pin_set(io0); nrf_gpio_pin_set(cs); delayMicroseconds(5); };
    const uint8_t ab0[1] = { 0xAB };      cmd(ab0, 1); end();   // out of deep power down first: it ignores the rest
    delayMicroseconds(50);
    const uint8_t ff[2] = { 0xFF, 0xFF }; cmd(ff, 2); end();
    const uint8_t re[1] = { 0x66 };       cmd(re, 1); end();
    const uint8_t rs[1] = { 0x99 };       cmd(rs, 1); end();
    delayMicroseconds(100);                 // tRST
    const uint8_t ab[4] = { 0xAB, 0, 0, 0 }; cmd(ab, 4);
    uint8_t dev = bbRead(sck, io1); end();
    delayMicroseconds(50);
    const uint8_t j[1] = { 0x9F };        cmd(j, 1);
    uint8_t a = bbRead(sck, io1), b = bbRead(sck, io1), c = bbRead(sck, io1); end();
    const uint8_t r[4] = { 0x90, 0, 0, 0 }; cmd(r, 4);
    uint8_t m = bbRead(sck, io1), d = bbRead(sck, io1); end();
    nrf_gpio_cfg_default(sck); nrf_gpio_cfg_default(io0); nrf_gpio_cfg_default(io1);
    nrf_gpio_cfg_default(io2); nrf_gpio_cfg_default(io3);
    snprintf(out, len, "pu=%d pd=%d ab=%02X 9f=%02X%02X%02X 90=%02X%02X", pu, pd, dev, a, b, c, m, d);
  }

private:
  // Every custom instruction with IO2 (WP#) and IO3 (HOLD#) driven HIGH. The core's
  // NRFX_QSPI_DEFAULT_CINSTR (and so nrfx_qspi_cinstr_quick_send / nrfx_qspi_mem_busy_check) drives them
  // LOW: a flash whose Quad Enable bit is still 0 (the factory default: WP#/HOLD# active) is then on
  // hold and answers nothing (JEDEC 000000, status 00 = never busy). Seen on a SenseCAP Solar P1; the
  // Xiao's flash had QE set before (Arduino/CircuitPython use), so it worked there.
  static nrfx_err_t cmd(uint8_t opc, nrf_qspi_cinstr_len_t len, const void* tx, void* rx) {
    nrf_qspi_cinstr_conf_t c = NRFX_QSPI_DEFAULT_CINSTR(opc, len);
    c.io2_level = true;
    c.io3_level = true;
    return nrfx_qspi_cinstr_xfer(&c, tx, rx);
  }
  static bool busy() {
    uint8_t sr = 0;
    return cmd(0x05, NRF_QSPI_CINSTR_LEN_2B, NULL, &sr) != NRFX_SUCCESS || (sr & 1);
  }

  // Sets the non-volatile Quad Enable bit once, so WP#/HOLD# stop being control pins and the
  // peripheral's own reads/writes (which do not drive IO2/IO3 like a custom instruction) cannot put the
  // chip on hold. Factory default is QE=0 on all three makers used on our boards. Every other bit is
  // written back as read (OTP lock / protection bits unchanged), and QE is read back.
  //   Puya P25Q16H (85 60 15) and Zetta ZD25WQ16B (BA 60 15): QE = status register 2 bit 1 (read 35h),
  //     WREN 06h + WRSR 01h with 2 bytes [SR1, SR2] (one byte would leave QE unchanged); tW <= 12 ms
  //   Macronix MX25R1635F (C2 28 15): QE = status register bit 6 (read 05h), WRSR 01h with 3 bytes
  //     [SR, CR1, CR2] (CR1/CR2 read with 15h and written back; what 1 byte does to them is not
  //     specified); tW <= 30 ms
  // Any other maker is left alone.
  bool quadEnable() {
    uint8_t w[3];
    nrf_qspi_cinstr_len_t wlen;
    if (_id[0] == 0x85 || _id[0] == 0xBA) {
      uint8_t sr1 = 0, sr2 = 0;
      if (cmd(0x35, NRF_QSPI_CINSTR_LEN_2B, NULL, &sr2) != NRFX_SUCCESS) return false;
      if (sr2 & 0x02) return true;
      if (cmd(0x05, NRF_QSPI_CINSTR_LEN_2B, NULL, &sr1) != NRFX_SUCCESS) return false;
      w[0] = sr1; w[1] = sr2 | 0x02;
      wlen = NRF_QSPI_CINSTR_LEN_3B;
    } else if (_id[0] == 0xC2) {
      uint8_t sr = 0, cr[2] = { 0, 0 };
      if (cmd(0x05, NRF_QSPI_CINSTR_LEN_2B, NULL, &sr) != NRFX_SUCCESS) return false;
      if (sr & 0x40) return true;
      if (cmd(0x15, NRF_QSPI_CINSTR_LEN_3B, NULL, cr) != NRFX_SUCCESS) return false;
      w[0] = sr | 0x40; w[1] = cr[0]; w[2] = cr[1];
      wlen = NRF_QSPI_CINSTR_LEN_4B;
    } else {
      return true;
    }
    if (cmd(0x06, NRF_QSPI_CINSTR_LEN_1B, NULL, NULL) != NRFX_SUCCESS) return false;   // write enable
    if (cmd(0x01, wlen, w, NULL) != NRFX_SUCCESS) return false;                         // WRSR
    unsigned long start = millis();
    while (busy()) {
      if (millis() - start > 100) return false;
      delay(1);
    }
    uint8_t r = 0;
    if (_id[0] == 0xC2) return cmd(0x05, NRF_QSPI_CINSTR_LEN_2B, NULL, &r) == NRFX_SUCCESS && (r & 0x40);
    return cmd(0x35, NRF_QSPI_CINSTR_LEN_2B, NULL, &r) == NRFX_SUCCESS && (r & 0x02);
  }

  bool waitIdle(uint32_t timeout_ms) {
    unsigned long start = millis();
    while (busy()) {
      if (millis() - start > timeout_ms) return false;
      yield();
    }
    return true;
  }

public:
  QspiStorage() : _on(false), _ok(false), _hold(false), _used(0), _stage(0), _err(0) { _id[0] = _id[1] = _id[2] = 0; }

  // true when a flash chip of at least 2 MB answers. Tried 3 times: a chip still starting after power up
  // (or after the bootloader) may miss the first try.
  bool begin() {
    for (int i = 0; i < 3; i++) {
      if (i) delay(20);
      if (probe()) return true;
    }
    return false;
  }

  bool probe() {
    _ok = false;
    _id[0] = _id[1] = _id[2] = 0;
    _err = 0;
    _stage = 1;
    if (!on()) return false;   // _err set by on()
    _stage = 2;
    nrfx_err_t e = cmd(0x9F, NRF_QSPI_CINSTR_LEN_4B, NULL, _id);   // JEDEC ID
    if (e != NRFX_SUCCESS) _err = (int)e - (int)NRFX_ERROR_BASE_NUM;
    else _stage = 3;
    _ok = e == NRFX_SUCCESS && _id[0] != 0 && _id[0] != 0xFF && _id[2] >= 0x15;
    if (_ok) {
      _stage = 4;
      _ok = quadEnable();   // without it the peripheral's reads/writes may still find the chip on hold
      if (_ok) _stage = 0;
    }
    off();
    return _ok;
  }
  bool ok() const { return _ok; }

  // `qspi`: probes again (by hand, then with the peripheral) and says what it saw, WITHOUT changing what
  // the repeater uses: the mailbox and LoRa OTA keep the choice made at boot (a flash found later is
  // used after a restart). When the flash is in use it is not touched (an OTA may be writing to it).
  void diagnose(char* out, size_t len) {
    if (_ok) { describe(out, len); return; }
    char bb[48];
    bitbangProbe(bb, sizeof(bb));
    uint8_t stage = _stage, id0 = _id[0], id1 = _id[1], id2 = _id[2];
    int err = _err;
    bool found = probe();
    char d[16];
    describe(d, sizeof(d));
    snprintf(out, len, "%s | %s%s", d, bb, found ? " (restart to use it)" : "");
    if (_on) off();
    _ok = false; _stage = stage; _err = err; _id[0] = id0; _id[1] = id1; _id[2] = id2;
  }

  // what the last probe saw, for `selftest` and `qspi`: "ok:856015" (JEDEC ID; P25Q16H), "init:5" (nrfx error
  // of the init, 5 = timeout: the chip did not answer the status read), "xfer:N" (the ID read failed),
  // "id:FFFFFF" / "id:000000" (no chip answers, or a chip under 2 MB), "qe:856015" (the Quad Enable bit
  // could not be set)
  void describe(char* out, size_t len) const {
    if (_stage == 1) snprintf(out, len, "init:%d", _err);
    else if (_stage == 2) snprintf(out, len, "xfer:%d", _err);
    else if (_stage == 4) snprintf(out, len, "qe:%02X%02X%02X", _id[0], _id[1], _id[2]);
    else snprintf(out, len, "%s:%02X%02X%02X", _ok ? "ok" : "id", _id[0], _id[1], _id[2]);
  }

  bool on() {
    _used = millis();
    if (_on) return true;
    nrfx_qspi_config_t cfg = NRFX_QSPI_DEFAULT_CONFIG(
        g_ADigitalPinMap[PIN_QSPI_SCK], g_ADigitalPinMap[PIN_QSPI_CS], g_ADigitalPinMap[PIN_QSPI_IO0],
        g_ADigitalPinMap[PIN_QSPI_IO1], g_ADigitalPinMap[PIN_QSPI_IO2], g_ADigitalPinMap[PIN_QSPI_IO3]);
    cfg.phy_if.sck_freq = NRF_QSPI_FREQ_32MDIV4;
    wake();
    nrfx_err_t e = nrfx_qspi_init(&cfg, NULL, NULL);   // NULL handler: blocking calls
    if (e != NRFX_SUCCESS) {
      _err = (int)e - (int)NRFX_ERROR_BASE_NUM;
      if (e == NRFX_ERROR_TIMEOUT) nrfx_qspi_uninit();   // it stays "initialized": the next try would be refused
      return false;
    }
    _on = true;
    return true;
  }

  void off() {
    if (!_on || _hold) return;
    // only a chip that answered can be busy: with no chip (or IO1 stuck at 1) the status read says
    // "busy" for good and each failed probe would wait the whole second
    if (_ok) waitIdle(1000);
    cmd(0xB9, NRF_QSPI_CINSTR_LEN_1B, NULL, NULL);   // deep power down: under 1 uA instead of ~15 uA standby
    nrfx_qspi_uninit();
    _on = false;
  }

  void hold(bool h) { _hold = h; if (h) on(); }   // kept on (e.g. right before the OTA copy)

  void loop() {
    if (_on && !_hold && millis() - _used > QSPI_IDLE_OFF_MS) off();
  }

  bool erase(uint32_t addr) {   // one 4 KB sector
    if (!on() || !waitIdle(500)) return false;
    bool r = nrfx_qspi_erase(NRF_QSPI_ERASE_LEN_4KB, addr) == NRFX_SUCCESS && waitIdle(500);
    _used = millis();
    return r;
  }

  bool write(uint32_t addr, const uint8_t* src, size_t len) {
    if (!on()) return false;
    while (len > 0) {
      // within one 256 byte page, in whole words (the tail padded with 0xFF: unprogrammed)
      uint32_t lead = addr & 3;
      uint32_t base = addr - lead;
      size_t room = 256 - (base & 255);
      size_t n = len < room - lead ? len : room - lead;
      size_t words = (lead + n + 3) / 4;
      memset(_buf, 0xFF, words * 4);
      memcpy((uint8_t*)_buf + lead, src, n);
      if (!waitIdle(100) || nrfx_qspi_write(_buf, words * 4, base) != NRFX_SUCCESS) return false;
      addr += n; src += n; len -= n;
    }
    _used = millis();
    return waitIdle(100);
  }

  bool read(uint32_t addr, uint8_t* dest, size_t len) {
    if (!on() || !waitIdle(500)) return false;
    while (len > 0) {
      uint32_t lead = addr & 3;
      uint32_t base = addr - lead;
      size_t n = len < sizeof(_buf) - lead ? len : sizeof(_buf) - lead;
      size_t words = (lead + n + 3) / 4;
      if (nrfx_qspi_read(_buf, words * 4, base) != NRFX_SUCCESS) return false;
      memcpy(dest, (uint8_t*)_buf + lead, n);
      addr += n; dest += n; len -= n;
    }
    _used = millis();
    return true;
  }
};

static_assert(QSPI_OTA_ADDR + QSPI_OTA_SIZE <= QSPI_MAILBOX_ADDR, "QSPI layout");
static_assert(QSPI_MAILBOX_ADDR + QSPI_MAILBOX_SLOTS * QSPI_MAILBOX_SLOT <= QSPI_HISTORY_ADDR, "QSPI layout");
static_assert(QSPI_HISTORY_ADDR + QSPI_HISTORY_SLOTS * QSPI_HISTORY_SLOT <= QSPI_SAFE_ADDR, "QSPI layout");
static_assert(QSPI_SAFE_ADDR + QSPI_SAFE_SLOTS * QSPI_SAFE_SLOT <= QSPI_BACKUP_ADDR, "QSPI layout");
static_assert(QSPI_MAILBOX_ADDR + QSPI_MAILBOX_SLOTS_OLD * QSPI_MAILBOX_SLOT == QSPI_BACKUP_ADDR, "QSPI layout: old mailbox");
static_assert(QSPI_BACKUP_ADDR + QSPI_BACKUP_SIZE <= 0x200000, "QSPI layout: 2 MB flash");
