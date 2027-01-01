/*
 * MeshCore: a few words on an I2C OLED (SSD1306 / SH1106) from the bootloader, so a board with a screen says
 * what it waits for: "Entering DFU...", "USB-DFU" (copy a UF2 file), "BLE-DFU" (with the time left in the
 * Bluetooth window after a double reset). Bit-banged I2C (no TWI driver: a few hundred bytes), the font of
 * OTAFIX's screen.c cut to the letters used here. Boards set OTA_OLED_SDA/SCL (board.h); OTA_OLED_SH1106 for
 * a 132-column SH1106. No OLED answering at 0x3C or 0x3D: nothing is drawn and the pins go back to inputs.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "boards.h"
#include "nrf_gpio.h"

#ifdef OTA_OLED_SDA

static const char chars[] = " -.0123456789:BCDEFGILNOPRSTUY";
static const uint8_t font[] = {
  0x00, 0x00, 0x00, 0x00, 0x00,  // ' '
  0x10, 0x10, 0x10, 0x10, 0x10,  // '-'
  0x00, 0x00, 0x60, 0x60, 0x00,  // '.'
  0x00, 0x3c, 0x42, 0x42, 0x3c,  // '0'
  0x00, 0x44, 0x7e, 0x40, 0x00,  // '1'
  0x00, 0x44, 0x62, 0x52, 0x4c,  // '2'
  0x00, 0x42, 0x4a, 0x4e, 0x32,  // '3'
  0x30, 0x28, 0x24, 0x7e, 0x20,  // '4'
  0x00, 0x4e, 0x4a, 0x4a, 0x32,  // '5'
  0x00, 0x3c, 0x4a, 0x4a, 0x30,  // '6'
  0x00, 0x02, 0x62, 0x12, 0x0e,  // '7'
  0x00, 0x34, 0x4a, 0x4a, 0x34,  // '8'
  0x00, 0x0c, 0x52, 0x52, 0x3c,  // '9'
  0x00, 0x00, 0x6c, 0x6c, 0x00,  // ':'
  0x7e, 0x4a, 0x4a, 0x4a, 0x34,  // 'B'
  0x00, 0x3c, 0x42, 0x42, 0x24,  // 'C'
  0x00, 0x7e, 0x42, 0x42, 0x3c,  // 'D'
  0x00, 0x7e, 0x4a, 0x4a, 0x42,  // 'E'
  0x00, 0x7e, 0x0a, 0x0a, 0x02,  // 'F'
  0x00, 0x3c, 0x42, 0x52, 0x34,  // 'G'
  0x00, 0x42, 0x7e, 0x42, 0x00,  // 'I'
  0x00, 0x7e, 0x40, 0x40, 0x40,  // 'L'
  0x00, 0x7e, 0x04, 0x08, 0x7e,  // 'N'
  0x3c, 0x42, 0x42, 0x42, 0x3c,  // 'O'
  0x00, 0x7e, 0x12, 0x12, 0x0c,  // 'P'
  0x00, 0x7e, 0x12, 0x12, 0x6c,  // 'R'
  0x00, 0x24, 0x4a, 0x52, 0x24,  // 'S'
  0x02, 0x02, 0x7e, 0x02, 0x02,  // 'T'
  0x00, 0x3e, 0x40, 0x40, 0x3e,  // 'U'
  0x06, 0x08, 0x70, 0x08, 0x06,  // 'Y'
};

// a nibble with each bit twice (rows doubled for the big title)
static const uint8_t dbl[16] = { 0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F, 0xC0, 0xC3, 0xCC, 0xCF, 0xF0, 0xF3, 0xFC, 0xFF };

static uint8_t _addr;   // 0: no OLED (or not looked for yet)

static NRF_GPIO_Type* port(uint32_t pin) { return pin >= 32 ? NRF_P1 : NRF_P0; }

// open drain by hand: the pin stays an input with its pull-up and OUT 0, only its direction changes
__attribute__((noinline)) static void line(uint32_t pin, bool high) {
  if (high) port(pin)->DIRCLR = 1u << (pin & 31);
  else port(pin)->DIRSET = 1u << (pin & 31);
  NRFX_DELAY_US(3);
}

static void pins_release(void) {   // as after reset: input, disconnected
  uint32_t const off = GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos;
  port(OTA_OLED_SDA)->DIRCLR = 1u << (OTA_OLED_SDA & 31);
  port(OTA_OLED_SCL)->DIRCLR = 1u << (OTA_OLED_SCL & 31);
  port(OTA_OLED_SDA)->PIN_CNF[OTA_OLED_SDA & 31] = off;
  port(OTA_OLED_SCL)->PIN_CNF[OTA_OLED_SCL & 31] = off;
}

static void pin_setup(uint32_t pin) {
  port(pin)->OUTCLR = 1u << (pin & 31);
  port(pin)->PIN_CNF[pin & 31] = GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos;   // input, connected, pull-up
}

static void start(void) {
  line(OTA_OLED_SDA, true);
  line(OTA_OLED_SCL, true);
  line(OTA_OLED_SDA, false);
  line(OTA_OLED_SCL, false);
}

static void stop(void) {
  line(OTA_OLED_SDA, false);
  line(OTA_OLED_SCL, true);
  line(OTA_OLED_SDA, true);
}

static bool put(uint8_t b) {
  for (int i = 7; i >= 0; i--) {
    line(OTA_OLED_SDA, (b >> i) & 1u);
    line(OTA_OLED_SCL, true);
    line(OTA_OLED_SCL, false);
  }
  line(OTA_OLED_SDA, true);
  line(OTA_OLED_SCL, true);
  bool ack = (port(OTA_OLED_SDA)->IN & (1u << (OTA_OLED_SDA & 31))) == 0;
  line(OTA_OLED_SCL, false);
  return ack;
}

// commands (control byte 0x00); n 0: just the address, for the probe
static bool cmds(uint8_t addr, const uint8_t* p, uint32_t n) {
  start();
  bool ok = put((uint8_t)(addr << 1));
  if (ok && n) {
    put(0x00);
    for (uint32_t i = 0; i < n; i++) put(p[i]);
  }
  stop();
  return ok;
}

static void at(uint8_t page, uint8_t x) {
#ifdef OTA_OLED_SH1106
  x += 2;   // 132 columns, the glass shows 2..129
#endif
  uint8_t c[3] = { (uint8_t)(0xB0 | page), (uint8_t)(x & 0x0F), (uint8_t)(0x10 | (x >> 4)) };
  cmds(_addr, c, 3);
}

static const uint8_t* glyph(char ch) {
  const char* f = strchr(chars, ch);
  return &font[(f ? f - chars : 0) * 5];
}

static void data_start(void) {
  start();
  put((uint8_t)(_addr << 1));
  put(0x40);
}

// a text on one page (scale 1) or two (scale 2), centred
static void text(uint8_t page, const char* s, int scale) {
  uint32_t n = strlen(s);
  uint8_t x = (uint8_t)((128 - n * 6 * scale) / 2);
  for (int half = 0; half < scale; half++) {
    at((uint8_t)(page + half), x);
    data_start();
    for (uint32_t i = 0; i < n; i++) {
      const uint8_t* g = glyph(s[i]);
      for (int col = 0; col < 6 * scale; col++) {
        uint8_t b = col / scale < 5 ? g[col / scale] : 0;
        if (scale == 2) b = dbl[(half ? b >> 4 : b) & 15];   // each row twice: low 4 rows above, high 4 below
        put(b);
      }
    }
    stop();
  }
}

static void clear_page(uint8_t page) {
  at(page, 0);
  data_start();
  for (int i = 0; i < 128; i++) put(0);
  stop();
}

static bool begin(void) {
  if (_addr) return true;
  pin_setup(OTA_OLED_SDA);
  pin_setup(OTA_OLED_SCL);
  for (uint8_t a = 0x3C; a <= 0x3D && !_addr; a++) {
    if (cmds(a, 0, 0)) _addr = a;
  }
  if (!_addr) {   // nothing there: the pins as they were after reset
    pins_release();
    return false;
  }
  static const uint8_t init[] = {
    0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
#ifdef OTA_OLED_SH1106
    0xAD, 0x8B,           // DC-DC on
#else
    0x8D, 0x14, 0x20, 0x02,   // charge pump on, page addressing
#endif
    0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6,
  };
  cmds(_addr, init, sizeof(init));
  for (uint8_t p = 0; p < 8; p++) clear_page(p);
  static const uint8_t on = 0xAF;
  cmds(_addr, &on, 1);
  return true;
}

// a title (big, pages 1-2) and a line under it (page 5); 0 leaves that part as it is
void oled_show(const char* title, const char* sub) {
  if (!begin()) return;
  if (title) {
    clear_page(1);
    clear_page(2);
    text(1, title, 2);
  }
  if (sub) {
    clear_page(5);
    text(5, sub, 1);
  }
}

// before the app starts: the screen off (an app with no display driver would leave the text up), pins released
void oled_end(void) {
  if (!_addr) return;
  static const uint8_t off = 0xAE;
  cmds(_addr, &off, 1);
  pins_release();
  _addr = 0;
}

#else
void oled_show(const char* title, const char* sub) { (void) title; (void) sub; }
void oled_end(void) { }
#endif
