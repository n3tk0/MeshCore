// SPDX-License-Identifier: GPL-3.0-only
#include "L2ProDisplay.h"
#include "L2ProBoard.h"
#include <Wire.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lgfx/v1/panel/Panel_NV3031B.hpp>

extern L2ProBoard board;

namespace {
class Lcd : public lgfx::LGFX_Device {
  lgfx::Panel_NV3031B _panel;
  lgfx::Bus_SPI _bus;
public:
  Lcd() {
    auto b = _bus.config();
    b.spi_host = SPI3_HOST; b.spi_mode = 3; b.freq_write = 75000000; b.freq_read = 16000000;
    b.spi_3wire = true; b.use_lock = true; b.dma_channel = SPI_DMA_CH_AUTO;
    b.pin_sclk = 42; b.pin_io0 = 41; b.pin_io1 = 40; b.pin_io2 = 39; b.pin_io3 = 38;
    _bus.config(b);
    _panel.setBus(&_bus);
    auto p = _panel.config();
    p.pin_cs = 46; p.pin_rst = -1; p.pin_busy = -1;   // the reset is on the expander
    p.memory_width = p.panel_width = 240; p.memory_height = p.panel_height = 320;
    p.offset_x = 0; p.offset_y = 0; p.offset_rotation = 1;
    p.readable = false; p.invert = true; p.rgb_order = true; p.dlen_16bit = false; p.bus_shared = false;
    _panel.config(p);
    setPanel(&_panel);
  }
};
Lcd* lcd = nullptr;
constexpr uint8_t LIGHT_ADDR = 0x2C;
}  // namespace

bool L2ProDisplay::light(uint8_t reg, uint8_t v) {
  for (int i = 0; i < 2; i++) {
    Wire.beginTransmission(LIGHT_ADDR);
    Wire.write(reg); Wire.write(v);
    if (Wire.endTransmission() == 0) return true;
  }
  return false;
}
bool L2ProDisplay::backlight(uint8_t pwm) {
  if (pwm == _level && _light_ok) return true;
  bool ok = true;
  if (!_light_ok) {
    if (!pwm) { _level = 0; return true; }
    ok = light(0x00, 0x01); delay(1);
    ok = ok && light(0x01, 0x01) && light(0x02, 0x00) && light(0x04, 0x4E) && light(0x05, 0xF0);
    for (uint8_t i = 0; ok && i < 4; i++) ok = light(0x14 + i, 200) && light(0x18 + i, pwm);   // the same current for the four strings, and the brightness before they are lit
    ok = ok && light(0x02, 0x0F) && light(0x0F, 0x55);
    delay(5);
    _light_ok = ok;
  }
  for (uint8_t i = 0; ok && i < 4; i++) ok = light(0x18 + i, pwm);
  if (ok && !pwm) { ok = light(0x02, 0x00) && light(0x0F, 0x55) && light(0x00, 0x00); if (ok) _light_ok = false; }   // the driver sleeps too
  if (!ok && ++_light_bad < 20) return false;            // the old level stays remembered, so the next call writes again
  _light_bad = 0; _level = pwm;
  return true;                                            // it does not answer at all: the rest goes on without it
}

bool L2ProDisplay::begin() {
  constexpr size_t BYTES = 320 * 240 * 2;
  _frame = (uint16_t*)heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM);
  _shown = (uint16_t*)heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM);
  _scratch = (uint16_t*)heap_caps_malloc(2 * BYTES, MALLOC_CAP_SPIRAM);
  if (!_frame || !_shown || !board.expanderOk()) return false;   // _scratch may be missing: the screens then change without sliding

  light(0x02, 0x00); light(0x0F, 0x55); light(0x00, 0x00);          // after a restart it may still be on: the panel starts with noise
  board.expSet(XP_LCD_CS, true);
  board.expSet(XP_LCD_PWR, true); delay(50);
  board.expSet(XP_LCD_RST, true); delay(10);
  board.expSet(XP_LCD_RST, false); delay(10);
  board.expSet(XP_LCD_RST, true); delay(120);
  lcd = new Lcd();
  if (!lcd->init()) return false;
  lcd->setColorDepth(16);
  initTouch();
  _ready = _on = true;
  rotate(0);
  return true;
}

void L2ProDisplay::rotate(uint8_t r) {
  _rot = r & 3;
  bool tall = _rot & 1;
  if (lcd) lcd->setRotation(_rot);
  setLogicalSize(tall ? 240 : 320, tall ? 320 : 240);
  canvas.attach(_frame, tall ? 240 : 320, tall ? 320 : 240);
  _all = true;
}

void L2ProDisplay::push() {
  if (!_ready || !_on) return;
  int w = canvas.w();
  lcd->startWrite();
  l2::changedRows(_frame, _shown, w, canvas.pixelRows(), _all, [&](int y, int rows, const uint16_t* px) { lcd->pushImage(0, y, w, rows, (const lgfx::rgb565_t*)px); });
  lcd->endWrite();
  _all = false;
}

// The first picture, before the settings and so the language are known. The very first start prepares two file systems.
void L2ProDisplay::drawTextCentered(int mid_x, int y, const char* s) {
  if (!_ready) return;
  const uint16_t ink = l2::rgb(0xF5EFE0), dim = l2::rgb(0xB9A98F), light = l2::rgb(0xFF9A56);
  if (strcmp(s, "Loading...")) { canvas.textC(*_font, mid_x, y, s, ink); return; }
  int h = canvas.pixelRows();
  for (int r = 40; r < 330; r += 34) canvas.ring(mid_x, h / 2 - 24, r, 1, l2::rgb(0x33261C));
  canvas.icon(l2::IC_TOWER, mid_x - 13, h / 2 - 37, 26, light);
  canvas.textC(l2::F19B, mid_x, h / 2 + 8, "L2 Pro", ink);
  uint8_t b[32]; bool first = true;
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "msgs");
  if (!p || esp_partition_read(p, 0, b, sizeof(b)) != ESP_OK) first = false;
  for (uint8_t v : b) first = first && v == 0xFF;
  if (first) { canvas.textC(l2::F14, mid_x, h / 2 + 36, "Първо пускане, до минута", dim); canvas.textC(l2::F14, mid_x, h / 2 + 56, "First start, up to a minute", dim); }
}

// ---------------------------------------------------------------- GT911, the touch chip

static bool tpRead(uint8_t addr, uint16_t reg, uint8_t* b, uint8_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg >> 8); Wire.write((uint8_t)reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(addr, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) b[i] = Wire.read();
  return true;
}
static void tpWrite(uint8_t addr, uint16_t reg, uint8_t v) {
  Wire.beginTransmission(addr);
  Wire.write(reg >> 8); Wire.write((uint8_t)reg); Wire.write(v);
  Wire.endTransmission();
}

void L2ProDisplay::turnOn() {
  if (!_ready || _on) return;
  lcd->wakeup();
  _on = true; _all = true;
  if (_tp_addr) {                                   // INT high wakes the touch chip, then it is its output again
    board.expSet(XP_TP_INT, true); delay(4);
    board.expInput(XP_TP_INT);
    _tp_woke = millis() | 1;
  }
}
void L2ProDisplay::turnOff() {
  if (!_ready || !_on) return;
  backlight(0);
  lcd->sleep();
  _on = false;
  if (_tp_addr) { board.expSet(XP_TP_INT, false); tpWrite(_tp_addr, 0x8040, 5); _tp_woke = 0; }   // 8 mA awake, 0.1 asleep; INT must be low before
}

bool L2ProDisplay::initTouch() {
  // the level of INT while the reset ends picks the address: low = 0x5D
  board.expSet(XP_TP_RST, false); board.expSet(XP_TP_INT, false); delay(10);
  board.expSet(XP_TP_RST, true); delay(60);
  board.expInput(XP_TP_INT); delay(10);
  uint8_t id[4];
  if (tpRead(0x5D, 0x8140, id, 4) && id[0] == '9') { _tp_addr = 0x5D; return true; }     // not 0x14, its other address: the microphone's converter is there, and asking would write into it
  Serial.println("GT911 not found");
  return false;
}

// true while a finger is down. Between two samples of the panel the last point stays.
bool L2ProDisplay::touch(int& x, int& y) {
  static int px, py;
  static bool down;
  static int errors;
  static uint32_t again;
  uint8_t st;
  if (!_tp_addr) return false;
  if (_tp_woke && millis() - _tp_woke < 60) return down = false;       // it needs about 50 ms to start again
  if (tpRead(_tp_addr, 0x814E, &st, 1)) { errors = 0; _tp_woke = 0; }
  else { st = 0; if (++errors > 5) down = false;                                // one bad reading does not lift the finger: that would end a held button
    if (errors > 5 && (_tp_woke || (errors > 15 && millis() - again > 3000))) { _tp_woke = 0; errors = 0; initTouch(); again = millis(); }
  }
  if (st & 0x80) {
    uint8_t b[4];
    down = false;
    if ((st & 0x0F) && tpRead(_tp_addr, 0x8150, b, 4)) {
      px = b[0] | b[1] << 8; py = b[2] | b[3] << 8;   // 0..239, 0..319 whatever the rotation of the picture
      down = true;
    }
    tpWrite(_tp_addr, 0x814E, 0);
  }
  if (!down) return false;
  int w = canvas.w(), h = canvas.pixelRows(), tx, ty;
  switch (_rot) {   // rotation 1 is the touch panel's own frame
    case 0: tx = w - 1 - py; ty = px; break;
    case 1: tx = px; ty = py; break;
    case 2: tx = py; ty = h - 1 - px; break;
    default: tx = w - 1 - px; ty = h - 1 - py; break;
  }
  x = tx < 0 ? 0 : tx >= w ? w - 1 : tx;
  y = ty < 0 ? 0 : ty >= h ? h - 1 : ty;
  return true;
}
