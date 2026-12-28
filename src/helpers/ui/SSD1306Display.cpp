#include "SSD1306Display.h"

#ifdef DISPLAY_CYRILLIC
void SSD1306Display::translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size) {
  translateUTF8ForDisplay(dest, src, dest_size, true, true);
}
#endif

bool SSD1306Display::i2c_probe(TwoWire& wire, uint8_t addr) {
  wire.beginTransmission(addr);
  uint8_t error = wire.endTransmission();
  return (error == 0);
}

#ifndef SSD1306_RESEND_MILLIS
  #define SSD1306_RESEND_MILLIS  10000   // an unchanged frame still goes out this often (a panel upset by a glitch heals)
#endif
#define SSD1306_REINIT_MILLIS    5000    // after an I2C error: set the panel up again, at most this often

// Color scheme
ColorVal UIColor::window_bkg = SSD1306_BLACK;
ColorVal UIColor::title_bkg = SSD1306_BLACK;
ColorVal UIColor::title_txt = SSD1306_WHITE;
ColorVal UIColor::primary_txt = SSD1306_WHITE;
ColorVal UIColor::secondary_txt = SSD1306_WHITE;
ColorVal UIColor::warning_txt = SSD1306_WHITE;
ColorVal UIColor::popup_bkg = SSD1306_BLACK;
ColorVal UIColor::popup_txt = SSD1306_WHITE;
ColorVal UIColor::corp_blue = SSD1306_WHITE;

bool SSD1306Display::begin() {
  _sent_hash = 0;   // the next frame goes out whole
  if (!_isOn) {
    if (_peripher_power) _peripher_power->claim();
    _isOn = true;
  }
  #if defined(PIN_OLED_CS) && defined(PIN_OLED_DC)
  bool ok = display.begin(SSD1306_SWITCHCAPVCC, DISPLAY_ADDRESS, true, false);
  setFlipped(_flipped);   // DISPLAY_ROTATION, plus the user's 180 degrees (lost on a power-gated panel otherwise)
  if (_dim || _contrast != 0xCF) { applyDrive(); setContrast(_contrast); }   // the brightness from before a re-init
  return ok;
  #else
  // The SA0 strap selects 0x3C or 0x3D and differs between modules: fall back to the other address
  // of the pair (as SH1106Display does). The Adafruit init runs even when nothing answered, because
  // it allocates the frame buffer that halt() and turnOn() use regardless.
  uint8_t addr = 0;
  if (i2c_probe(Wire, DISPLAY_ADDRESS)) addr = DISPLAY_ADDRESS;
  else if (i2c_probe(Wire, DISPLAY_ADDRESS ^ 1)) addr = DISPLAY_ADDRESS ^ 1;
  bool ok = display.begin(SSD1306_SWITCHCAPVCC, addr ? addr : DISPLAY_ADDRESS, true, false);
  setFlipped(_flipped);   // as SH1106Display: after the init
  if (_dim || _contrast != 0xCF) { applyDrive(); setContrast(_contrast); }   // the brightness from before a re-init
  return addr != 0 && ok;
  #endif
}

void SSD1306Display::turnOn() {
  if (!_isOn) {
    if (_peripher_power) _peripher_power->claim();
    _isOn = true;  // set before begin() to prevent double claim
    if (_peripher_power) begin();  // re-init display after power was cut
  }
  display.ssd1306_command(SSD1306_DISPLAYON);
}

void SSD1306Display::turnOff() {
  display.ssd1306_command(SSD1306_DISPLAYOFF);
  if (_isOn) {
    if (_peripher_power) {
#if PIN_OLED_RESET >= 0
      digitalWrite(PIN_OLED_RESET, LOW);
#endif
      _peripher_power->release();
    }
    _isOn = false;
  }
}

void SSD1306Display::setContrast(uint8_t level) {
  _contrast = level;
  display.ssd1306_command(SSD1306_SETCONTRAST);
  display.ssd1306_command(level);
}

// Night dimming beyond contrast: VCOMH (0xDB) down from ~0.77 to ~0.65 Vcc, and for the dimmest
// level also the shortest pre-charge phases (0xD9, 1 + 1 clocks instead of the charge-pump 0xF1).
void SSD1306Display::setDim(uint8_t level) {
  _dim = level > 2 ? 2 : level;
  applyDrive();
}

void SSD1306Display::applyDrive() {
  display.ssd1306_command(SSD1306_SETPRECHARGE);
  display.ssd1306_command(_dim >= 2 ? 0x11 : 0xF1);
  display.ssd1306_command(SSD1306_SETVCOMDETECT);
  display.ssd1306_command(_dim >= 1 ? 0x00 : 0x40);
}

void SSD1306Display::clear() {
  display.clearDisplay();
  display.display();
  _sent_hash = 0;
}

void SSD1306Display::startFrame(ColorVal bkg) {
#if defined(WIRE_MESHCORE_TIMEOUT) && !(defined(PIN_OLED_CS) && defined(PIN_OLED_DC))
  // here, not in endFrame(): the Adafruit init clears the frame buffer, and this frame is drawn from scratch anyway
  // the first time at once; again only every SSD1306_REINIT_MILLIS while errors go on (a bus that stays disturbed)
  if (_need_reinit && _isOn && (_reinit_at == 0 || millis() - _reinit_at >= SSD1306_REINIT_MILLIS)) {
    _need_reinit = false;
    _reinit_at = millis() | 1;
    begin();   // applies the brightness again
  }
#endif
  display.clearDisplay();  // TODO: apply 'bkg'
  _color = SSD1306_WHITE;
  display.setTextColor(_color);
  display.setTextSize(1);
#ifdef DISPLAY_CYRILLIC
  _text_size = 1;
  display.setTextFont(NULL);
#endif
  display.cp437(true);         // Use full 256 char 'Code Page 437' font
}

void SSD1306Display::setTextSize(int sz) {
  display.setTextSize(sz);
#ifdef DISPLAY_CYRILLIC
  _text_size = sz;
  display.setTextFont(NULL);
#endif
}

#ifdef DISPLAY_CYRILLIC
void SSD1306Display::setTextFont(const TextFont* font) {
  display.setTextSize(1);
  _text_size = 1;
  display.setTextFont(font);
}
#endif

void SSD1306Display::setColor(ColorVal c) {
  _color = c;
  display.setTextColor(_color);
}

void SSD1306Display::setCursor(int x, int y) {
  display.setCursor(x, y);
}

void SSD1306Display::print(const char* str) {
  display.print(str);
#ifdef DISPLAY_CYRILLIC
  display.flushUtf8();   // draw a trailing lone lead byte
#endif
}

void SSD1306Display::fillRect(int x, int y, int w, int h) {
  display.fillRect(x, y, w, h, _color);
}

void SSD1306Display::drawRect(int x, int y, int w, int h) {
  display.drawRect(x, y, w, h, _color);
}

void SSD1306Display::drawXbm(int x, int y, const uint8_t* bits, int w, int h) {
  display.drawBitmap(x, y, bits, w, h, _color);
}

uint16_t SSD1306Display::getTextWidth(const char* str) {
#ifdef DISPLAY_CYRILLIC
  const TextFont* f = display.textFont();
  return utf8CharCount(str) * (f ? f->w : 6 * _text_size);
#else
  int16_t x1, y1;
  uint16_t w, h;
  display.getTextBounds(str, 0, 0, &x1, &y1, &w, &h);
  return w;
#endif
}


// A frame equal to the one on the panel is not sent: 1 KB over I2C keeps the CPU busy ~25 ms per frame.
// An I2C error while sending (a brown-out or ESD reset of the panel, a disturbed bus) can leave the panel
// blank or unconfigured until a restart: it is set up again (begin()) before the next frame.
void SSD1306Display::endFrame() {
  const uint8_t* buf = display.getBuffer();
  if (buf == NULL) return;   // the Adafruit init could not get its frame buffer: nothing to send
  uint32_t h = 2166136261UL;
  for (int i = 0; i < 128 * 64 / 8; i++) h = (h ^ buf[i]) * 16777619UL;
  if (h == 0) h = 1;
  if (h == _sent_hash && millis() - _sent_at < SSD1306_RESEND_MILLIS) return;
#if defined(WIRE_MESHCORE_TIMEOUT) && !(defined(PIN_OLED_CS) && defined(PIN_OLED_DC))
  uint32_t errors = Wire.errorCount();
  display.display();
  if (Wire.errorCount() != errors) {
    _sent_hash = 0;
    _need_reinit = true;
    return;
  }
#else
  display.display();
#endif
  _sent_hash = h;
  _sent_at = millis();
}
