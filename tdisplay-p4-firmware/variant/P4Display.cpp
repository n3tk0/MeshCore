// SPDX-License-Identifier: GPL-3.0-only
#include "P4Display.h"
#include "P4Board.h"
#include <Wire.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <esp_cache.h>
#include <esp_ldo_regulator.h>
#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_io.h>
#include <hal/axi_icm_ll.h>
#include <freertos/semphr.h>
#include "panels.h"

// colours of the plain MeshCore screens (only "Loading..." is drawn with them here); LGFXDisplay.cpp has them on the L2 Pro
ColorVal UIColor::window_bkg = 0x0000, UIColor::title_bkg = 0x001F, UIColor::title_txt = 0xFFFF, UIColor::primary_txt = 0xFFFF,
         UIColor::secondary_txt = (18 << 11) | (36 << 5) | 18, UIColor::warning_txt = 0xFD20, UIColor::popup_bkg = 0x07FF,
         UIColor::popup_txt = 0x0000, UIColor::corp_blue = 0x001A;

extern P4Board board;

namespace {
esp_ldo_channel_handle_t phy_ldo = nullptr;
esp_lcd_dsi_bus_handle_t dsi = nullptr;
esp_lcd_panel_io_handle_t io = nullptr;
esp_lcd_panel_handle_t dpi = nullptr;

struct Timing { int w, h, hsync, hbp, hfp, vsync, vbp, vfp; };
// from LILYGO's board description (T-Display-P4 config.h): two lanes of 1000 Mbit/s, 60 MHz pixel clock, RGB565
constexpr Timing AMOLED_T = {568, 1232, 50, 150, 50, 40, 120, 80};
constexpr Timing TFT_T = {540, 1168, 28, 26, 20, 2, 22, 200};
constexpr uint8_t GT9895_ADDR = 0x5D, HI8561_TP_ADDR = 0x68;
constexpr int PT4103_PIN = 51;               // TFT backlight enable, PWM up to 1 kHz (its soft start)

// The DSI driver starts every frame anew in an interrupt, on the core that made the link. When that comes late the panel gets
// nothing and turns blue for a moment, or stays so. The interface, the files and the card work on core 1 and keep interrupts off
// for longer pieces there: so the link is made on core 0.
template <class F> bool onCore0(F f) {
  struct Job { F& f; SemaphoreHandle_t done; bool ok; } j{f, xSemaphoreCreateBinary(), false};
  if (!j.done) return false;
  auto run = [](void* a) { Job* j = (Job*)a; j->ok = j->f(); xSemaphoreGive(j->done); vTaskDelete(nullptr); };
  if (xTaskCreatePinnedToCore(run, "dsi", 6144, &j, 5, nullptr, 0) == pdPASS) xSemaphoreTake(j.done, portMAX_DELAY);
  vSemaphoreDelete(j.done);
  return j.ok;
}
// What the cache holds of the picture goes out to the PSRAM in pieces: one call keeps the interrupts off until it is done.
void writeOut(uint16_t* p, size_t bytes) {
  constexpr size_t STEP = 16 * 1024;
  for (uint8_t* b = (uint8_t*)p; bytes;) {
    size_t n = std::min(bytes, STEP);
    esp_cache_msync(b, n, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    b += n; bytes -= n;
  }
}
}  // namespace

bool P4Display::cmd(uint8_t c, const uint8_t* d, int n) { return io && esp_lcd_panel_io_tx_param(io, c, d, n) == ESP_OK; }

// n, command, n bytes; 0xFF ms = a pause; 0xFE = the end (panels.h)
bool P4Display::sendInit(const uint8_t* t) {
  for (;;) {
    uint8_t n = *t++;
    if (n == 0xFE) return true;
    if (n == 0xFF) { delay(*t++); continue; }
    uint8_t c = *t++;
    if (!cmd(c, n ? t : nullptr, n)) return false;
    t += n;
  }
}

// The DSI link and the picture's memory; the panel is out of reset. On core 0, see onCore0().
bool P4Display::link() {
  const Timing& T = _panel == AMOLED ? AMOLED_T : TFT_T;
  const size_t bytes = (size_t)_pw * _ph * 2;
  // phy_clk_src stays 0: the library takes the clock its chip revision has. MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT is the crystal,
  // which only revision 3 can use here: on the older ones the library calls abort(), and the device restarts in a circle.
  esp_lcd_dsi_bus_config_t bus = {}; bus.bus_id = 0; bus.num_data_lanes = 2; bus.lane_bit_rate_mbps = 1000;
  if (esp_lcd_new_dsi_bus(&bus, &dsi) != ESP_OK) { printf("screen: no link\n"); return false; }
  esp_lcd_dbi_io_config_t ioc = {}; ioc.virtual_channel = 0; ioc.lcd_cmd_bits = 8; ioc.lcd_param_bits = 8;
  if (esp_lcd_new_panel_io_dbi(dsi, &ioc, &io) != ESP_OK) { printf("screen: no commands\n"); return false; }
  esp_lcd_dpi_panel_config_t pc = {};
  pc.virtual_channel = 0; pc.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT; pc.dpi_clock_freq_mhz = 60;
  pc.in_color_format = LCD_COLOR_FMT_RGB565; pc.out_color_format = LCD_COLOR_FMT_RGB565; pc.num_fbs = 1;
  pc.video_timing = { (uint32_t)T.w, (uint32_t)T.h, (uint32_t)T.hsync, (uint32_t)T.hbp, (uint32_t)T.hfp, (uint32_t)T.vsync, (uint32_t)T.vbp, (uint32_t)T.vfp };
  if (esp_lcd_new_panel_dpi(dsi, &pc, &dpi) != ESP_OK) { printf("screen: no video\n"); return false; }
  if (!sendInit(_panel == AMOLED ? RM69A10_INIT : HI8561_INIT)) { printf("screen: start-up commands not taken\n"); return false; }    // they end with sleep out and display on
  void* fb = nullptr;
  if (esp_lcd_panel_init(dpi) != ESP_OK || esp_lcd_dpi_panel_get_frame_buffer(dpi, 1, &fb) != ESP_OK || !fb) { printf("screen: no picture memory\n"); return false; }
  _fb = (uint16_t*)fb;
  memset(_fb, 0, bytes); writeOut(_fb, bytes);
  // the DMA that feeds the panel goes before the processor at the PSRAM
  axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0, 15, 15);      // port 0: to the DSI
  axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1, 15, 15);      // port 1: from the PSRAM
  _level = 0;                                // as the start-up commands leave it
  return true;
}
void P4Display::unlink() {
  _fb = nullptr;
  if (dpi) { esp_lcd_panel_del(dpi); dpi = nullptr; }
  if (io) { esp_lcd_panel_io_del(io); io = nullptr; }
  if (dsi) { esp_lcd_del_dsi_bus(dsi); dsi = nullptr; }
}

bool P4Display::begin() {
  if (!board.expanderOk()) return false;
  // The order, the pauses and the 1.83 V are those with which wadamesh runs on real boards of both kinds (with 2.5 V, which
  // LILYGO's driver asks for, their AMOLED stayed dark): first the DSI PHY's supply, then the reset, then the DSI link.
  esp_ldo_channel_config_t ldo = {}; ldo.chan_id = 3; ldo.voltage_mv = 1830;
  if (!phy_ldo) { esp_err_t e = esp_ldo_acquire_channel(&ldo, &phy_ldo); if (e != ESP_OK) { printf("screen: LDO3 %s\n", esp_err_to_name(e)); return false; } }
  delay(100);
  // the panel and its touch out of reset; the touch chip that answers says which panel it is
  board.expSet(XP_LCD_RST, true); board.expSet(XP_TP_RST, true); delay(200);
  board.expSet(XP_LCD_RST, false); board.expSet(XP_TP_RST, false); delay(200);
  board.expSet(XP_LCD_RST, true); board.expSet(XP_TP_RST, true); delay(200);
  board.expInput(XP_TP_INT);
  Wire.beginTransmission(GT9895_ADDR);
  _panel = Wire.endTransmission() == 0 ? AMOLED : TFT;
  const Timing& T = _panel == AMOLED ? AMOLED_T : TFT_T;
  _pw = T.w; _ph = T.h;
  printf("screen: %s %dx%d\n", _panel == AMOLED ? "AMOLED RM69A10" : "TFT HI8561", _pw, _ph);

  const size_t bytes = (size_t)_pw * _ph * 2;
  _frame = (uint16_t*)heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM);
  _shown = (uint16_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
  _scratch = (uint16_t*)heap_caps_malloc(2 * bytes, MALLOC_CAP_SPIRAM);
  if (!_frame || !_shown) return false;   // _scratch may be missing: the screens then change without sliding

  if (!onCore0([this] { return link(); })) { onCore0([this] { unlink(); return true; }); return false; }
  if (_panel == TFT) { ledcAttach(PT4103_PIN, 1000, 8); ledcWrite(PT4103_PIN, 0); }
  initTouch();
  _ready = _on = true;
  rotate(_rot);
  backlight(160);                            // the first picture, before the settings are known
  printf("screen: ok, touch %02x\n", _tp_addr);
  return true;
}

void P4Display::rotate(uint8_t r) {
  _rot = r & 3;
  bool tall = _rot & 1;
  int w = tall ? _pw : _ph, h = tall ? _ph : _pw;
  setLogicalSize(w / l2::K, h / l2::K);
  canvas.attach(_frame, w, h);
  _all = true;
}

// Rows y0.. of the canvas (in pixels) into the panel's frame. The panel is upright: rotation 3 is a plain copy.
void P4Display::copyOut(int y0, int rows) {
  const int cw = canvas.physW();
  const uint16_t* src = _frame + y0 * cw;
  switch (_rot) {
    case 3: memcpy(_fb + y0 * _pw, src, rows * cw * 2); break;      // upright as the panel is made
    case 1: for (int j = 0; j < rows; j++) { uint16_t* d = _fb + (_ph - 1 - (y0 + j)) * _pw + _pw - 1; const uint16_t* s = src + j * cw; for (int i = 0; i < cw; i++) *d-- = s[i]; } break;
    case 0:   // lying, turned left: the top of the picture is the panel's left side
      for (int j = 0; j < rows; j++) { const uint16_t* s = src + j * cw; uint16_t* d = _fb + (y0 + j); for (int i = 0; i < cw; i++) d[(_ph - 1 - i) * _pw] = s[i]; }
      break;
    default:
      for (int j = 0; j < rows; j++) { const uint16_t* s = src + j * cw; uint16_t* d = _fb + (_pw - 1 - (y0 + j)); for (int i = 0; i < cw; i++) d[i * _pw] = s[i]; }
      break;
  }
}

void P4Display::push() {
  if (!_ready || !_on) return;
  const int w = canvas.physW(), h = canvas.physH();
  int lo = h, hi = -1;
  l2::changedRows(_frame, _shown, w, h, _all, [&](int y, int rows, const uint16_t*) { copyOut(y, rows); lo = std::min(lo, y); hi = std::max(hi, y + rows); });
  _all = false;
  if (hi < 0) return;
  // the DSI controller reads the frame from the PSRAM, past the cache: write it out
  if (_rot & 1) { const int a = _rot == 3 ? lo : _ph - hi, b = _rot == 3 ? hi : _ph - lo; writeOut(_fb + a * _pw, (size_t)(b - a) * _pw * 2); }
  else writeOut(_fb, (size_t)_pw * _ph * 2);
}

bool P4Display::backlight(uint8_t pwm) {
  if (!_ready || !io) return true;
  if (_panel == AMOLED) { if (!cmd(0x51, &pwm, 1)) return false; }      // write display brightness
  else ledcWrite(PT4103_PIN, pwm);
  _level = pwm;
  return true;
}

// The link goes with the picture: a light sleep stops its clocks in the middle of a frame, and it does not come back from that.
// So every wake makes it anew, in some 200 ms.
void P4Display::turnOn() {
  if (!_ready || _on) return;
  if (uint32_t s = millis() - _off_at; s < 120) delay(120 - s);   // the panel wants its time after SLPIN
  for (int i = 0; ; i++) {
    if (_panel == AMOLED || i) { board.expSet(XP_LCD_RST, false); delay(10); board.expSet(XP_LCD_RST, true); delay(i ? 200 : 30); }
    if (onCore0([this] { return link(); })) break;
    onCore0([this] { unlink(); return true; });
    printf("screen: did not wake\n");
    if (i == 2) esp_restart();
  }
  _on = true; _all = true;
  _tp_woke = millis() | 1;
}
void P4Display::turnOff() {
  if (!_ready || !_on) return;
  backlight(0);
  cmd(0x28); cmd(0x10);                        // display off, sleep in
  delay(20);                                   // a frame for the panel to take it
  _on = false; _off_at = millis();
  onCore0([this] { unlink(); return true; });
}

// Before "off": the panel sleeps, then the DSI link and its PHY supply (LDO3) go too. Only a restart brings them back.
void P4Display::shutdown() {
  turnOff();
  if (phy_ldo) { esp_ldo_release_channel(phy_ldo); phy_ldo = nullptr; }
  _ready = false;
}

// The first picture, before the settings and so the language are known. The very first start prepares two file systems.
void P4Display::drawTextCentered(int mid_x, int y, const char* s) {
  if (!_ready) return;
  const uint16_t ink = l2::rgb(0xF5EFE0), dim = l2::rgb(0xB9A98F), light = l2::rgb(0xFF9A56);
  if (strcmp(s, "Loading...")) { canvas.textC(*_font, mid_x, y, s, ink); return; }
  int h = canvas.pixelRows();
  for (int r = 40; r < 400; r += 34) canvas.ring(mid_x, h / 2 - 24, r, 1, l2::rgb(0x33261C));
  canvas.icon(l2::IC_TOWER, mid_x - 13, h / 2 - 37, 26, light);
  canvas.textC(l2::F19B, mid_x, h / 2 + 8, "T-Display P4", ink);
  uint8_t b[32]; bool first = true;
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "msgs");
  if (!p || esp_partition_read(p, 0, b, sizeof(b)) != ESP_OK) first = false;
  for (uint8_t v : b) first = first && v == 0xFF;
  if (first) { canvas.textC(l2::F14, mid_x, h / 2 + 36, "Първо пускане, до минута", dim); canvas.textC(l2::F14, mid_x, h / 2 + 56, "First start, up to a minute", dim); }
}

// ---------------------------------------------------------------- touch
// GT9895 (Goodix "Berlin"): registers have 32-bit addresses, sent big endian. A report is an 8-byte header (byte 0 bit 7:
// a touch, byte 2 low nibble: how many fingers) and 8 bytes per finger (x, y little endian at 2 and 4); 0 written to the
// first byte gives the place free for the next one.
// HI8561: its RAM is read with F3 + address + 03; at 0x20011000 a table says where the report of the fingers is: a count,
// two bytes, then 5 bytes per finger (x, y big endian).
namespace {
constexpr uint32_t GT_TOUCH = 0x00010308;
constexpr uint32_t HI_ERAM = 0x20011000;
uint32_t hi_report = 0;
bool gtRead(uint32_t reg, uint8_t* b, uint8_t n) {
  Wire.beginTransmission(GT9895_ADDR);
  Wire.write(reg >> 24); Wire.write(reg >> 16); Wire.write(reg >> 8); Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(GT9895_ADDR, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) b[i] = Wire.read();
  return true;
}
void gtClear() {
  Wire.beginTransmission(GT9895_ADDR);
  Wire.write(GT_TOUCH >> 24); Wire.write(GT_TOUCH >> 16); Wire.write(GT_TOUCH >> 8); Wire.write(GT_TOUCH); Wire.write(0);
  Wire.endTransmission();
}
bool hiRead(uint32_t a, uint8_t* b, uint8_t n) {
  Wire.beginTransmission(HI8561_TP_ADDR);
  Wire.write(0xF3); Wire.write(a >> 24); Wire.write(a >> 16); Wire.write(a >> 8); Wire.write(a); Wire.write(0x03);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(HI8561_TP_ADDR, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) b[i] = Wire.read();
  return true;
}
uint32_t le32(const uint8_t* b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
}  // namespace

bool P4Display::initTouch() {
  _tp_addr = 0;
  if (_panel == AMOLED) {
    uint8_t h[8];
    if (gtRead(GT_TOUCH, h, 8)) { _tp_addr = GT9895_ADDR; gtClear(); }
  } else {
    uint8_t b[8];
    for (int i = 0; i < 25 && !_tp_addr; i++) {          // it is ready when 0xA55A stands at the beginning of its RAM
      if (hiRead(HI_ERAM, b, 2) && (b[0] | b[1] << 8) == 0xA55A) {
        // the sections: 2 bytes count of the first kind, their table (25 x 8) from +4, then the count of the second kind and its table
        uint32_t second = HI_ERAM + 4 + 25 * 8;
        if (hiRead(second + 4 + 1 * 8, b, 8)) { hi_report = le32(b); if (hi_report >= HI_ERAM && hi_report < HI_ERAM + 4096) _tp_addr = HI8561_TP_ADDR; }
      }
      if (!_tp_addr) delay(4);
    }
  }
  return _tp_addr;
}

int P4Display::rawTouch(int& x, int& y) {
  if (_tp_addr == GT9895_ADDR) {
    uint8_t b[16];
    if (!gtRead(GT_TOUCH, b, 16)) return -1;
    if (!b[0]) return -1;                        // no new report since the last one (it makes one each scan)
    bool down = (b[0] & 0x80) && (b[2] & 0x0F);
    if (down) { x = (b[8 + 2] | b[8 + 3] << 8) * _pw / 1060; y = (b[8 + 4] | b[8 + 5] << 8) * _ph / 2400; }    // LILYGO: the chip counts 1060 x 2400
    gtClear();
    return down;
  }
  uint8_t b[8];
  if (!hiRead(hi_report, b, 8)) return -1;
  if (!b[0] || b[0] > 10) return 0;
  x = b[3] << 8 | b[4]; y = b[5] << 8 | b[6];
  return !(x == 0xFFFF && y == 0xFFFF);
}

// true while a finger is down. Between two samples of the panel the last point stays.
bool P4Display::touch(int& x, int& y) {
  static int px, py;
  static uint32_t heard;
  static bool down;
  if (!_tp_addr) { if (_ready && millis() - _tp_at > 5000) { _tp_at = millis(); initTouch(); } return false; }
  if (_tp_woke && millis() - _tp_woke < 60) return down = false;
  _tp_woke = 0;
  int rx, ry;
  int d = rawTouch(rx, ry);
  uint32_t ms = millis();
  if (d > 0) { px = rx; py = ry; down = true; heard = ms; }
  else if (d == 0 || ms - heard > 120) down = false;   // a report without a finger, or none for a while (a lost lift): up
  if (!down) return false;
  int tx, ty;                                    // panel pixels (upright) into canvas pixels
  switch (_rot) {
    case 3: tx = px; ty = py; break;
    case 1: tx = _pw - 1 - px; ty = _ph - 1 - py; break;
    case 0: tx = _ph - 1 - py; ty = px; break;
    default: tx = py; ty = _pw - 1 - px; break;
  }
  int w = canvas.w(), h = canvas.pixelRows();
  tx /= l2::K; ty /= l2::K;
  x = tx < 0 ? 0 : tx >= w ? w - 1 : tx;
  y = ty < 0 ? 0 : ty >= h ? h - 1 : ty;
  return true;
}
