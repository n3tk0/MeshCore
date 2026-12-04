#include "SH1106Display.h"
#include <Adafruit_GrayOLED.h>
#include "Adafruit_SH110X.h"

bool SH1106Display::i2c_probe(TwoWire &wire, uint8_t addr)
{
  wire.beginTransmission(addr);
  uint8_t error = wire.endTransmission();
  return (error == 0);
}

// Color scheme
__attribute__((weak)) ColorVal UIColor::window_bkg = SH110X_BLACK;
__attribute__((weak)) ColorVal UIColor::title_bkg = SH110X_BLACK;
__attribute__((weak)) ColorVal UIColor::title_txt = SH110X_WHITE;
__attribute__((weak)) ColorVal UIColor::primary_txt = SH110X_WHITE;
__attribute__((weak)) ColorVal UIColor::secondary_txt = SH110X_WHITE;
__attribute__((weak)) ColorVal UIColor::warning_txt = SH110X_WHITE;
__attribute__((weak)) ColorVal UIColor::popup_bkg = SH110X_BLACK;
__attribute__((weak)) ColorVal UIColor::popup_txt = SH110X_WHITE;
__attribute__((weak)) ColorVal UIColor::corp_blue = SH110X_WHITE;

bool SH1106Display::begin()
{
  // Wire must already be initialised by board.begin() before this is called.
  // Boards with non-standard SH1106 addresses should define DISPLAY_ADDRESS
  // in their variant/platformio configuration. The SA0 strap selects 0x3C or
  // 0x3D and differs between revisions of the same board (e.g. T-Beam
  // Supreme), so fall back to the other address of the pair.
  uint8_t addr = 0;
  if (i2c_probe(Wire, DISPLAY_ADDRESS)) {
    addr = DISPLAY_ADDRESS;
  } else if (i2c_probe(Wire, DISPLAY_ADDRESS ^ 1)) {
    addr = DISPLAY_ADDRESS ^ 1;
  }
  // Run the Adafruit init even when no panel answered: it is what allocates
  // the frame buffer and the I2C device. Skipping it leaves i2c_dev and
  // spi_dev NULL, and UITask::begin() calls turnOn() regardless of our
  // return value, which then dereferences the null spi_dev.
  bool ok = display.begin(addr ? addr : DISPLAY_ADDRESS, true);
#ifdef DISPLAY_ROTATION
  display.setRotation(DISPLAY_ROTATION);   // as SSD1306Display
#endif
  if (_dim || _contrast != 0xFF) { applyDrive(); setContrast(_contrast); }   // the brightness from before a re-init
  return addr != 0 && ok;
}

void SH1106Display::setContrast(uint8_t level)
{
  _contrast = level;
  // Two-byte commands go in ONE I2C transaction (as the Adafruit init does): oled_command() per byte puts a
  // STOP + new control byte between opcode and operand, which SH1106 panels may not take.
  uint8_t cmd[] = { SH110X_SETCONTRAST, level };
  display.oled_commandList(cmd, sizeof(cmd));
}

// Night dimming beyond contrast, as SSD1306Display does: VCOM deselect (0xDB) down from the init 0x40 to
// 0x00 (~0.77 -> ~0.43 Vref), and for the dimmest level also the shortest pre-charge phases (0xD9, 1 + 1
// clocks instead of the init 0x1F).
void SH1106Display::setDim(uint8_t level)
{
  uint8_t d = level > 2 ? 2 : level;
  if (d == _dim) return;   // normal boot/wake (dim 0) never touches pre-charge/VCOM: the init values stay
  _dim = d;
  applyDrive();
}

void SH1106Display::applyDrive()
{
  // The Wio Tracker L1 panel only takes new pre-charge/VCOM values at display-on (seen on hardware: after
  // the darkest level the panel stayed dark until it was switched off and on). So when it is on, wrap
  // the change in OFF/ON, as the Adafruit init sets them while off. Only happens when the night level changes.
  uint8_t cmd[] = { SH110X_DISPLAYOFF,
                    SH110X_SETPRECHARGE, (uint8_t)(_dim >= 2 ? 0x11 : 0x1F),
                    SH110X_SETVCOMDETECT, (uint8_t)(_dim >= 1 ? 0x00 : 0x40),
                    SH110X_DISPLAYON };
  if (_isOn) display.oled_commandList(cmd, sizeof(cmd));
  else display.oled_commandList(cmd + 1, sizeof(cmd) - 2);   // off: stays off, turnOn() applies them
}

void SH1106Display::turnOn()
{
  display.oled_command(SH110X_DISPLAYON);
  _isOn = true;
}

void SH1106Display::turnOff()
{
  display.oled_command(SH110X_DISPLAYOFF);
  _isOn = false;
}

void SH1106Display::clear()
{
  display.clearDisplay();
  display.display();
}

void SH1106Display::startFrame(ColorVal bkg)
{
  display.clearDisplay(); // TODO: apply 'bkg'
  _color = SH110X_WHITE;
  display.setTextColor(_color);
  display.setTextSize(1);
#ifdef DISPLAY_CYRILLIC
  _text_size = 1;
  display.setTextFont(NULL);
#endif
  display.cp437(true); // Use full 256 char 'Code Page 437' font
}

void SH1106Display::setTextSize(int sz)
{
  display.setTextSize(sz);
#ifdef DISPLAY_CYRILLIC
  _text_size = sz;
  display.setTextFont(NULL);
#endif
}

#ifdef DISPLAY_CYRILLIC
void SH1106Display::setTextFont(const TextFont* font)
{
  display.setTextSize(1);
  _text_size = 1;
  display.setTextFont(font);
}
#endif

void SH1106Display::setColor(ColorVal c)
{
  _color = c;
  display.setTextColor(_color);
}

void SH1106Display::setCursor(int x, int y)
{
  display.setCursor(x, y);
}

void SH1106Display::print(const char *str)
{
  display.print(str);
#ifdef DISPLAY_CYRILLIC
  display.flushUtf8();
#endif
}

void SH1106Display::fillRect(int x, int y, int w, int h)
{
  display.fillRect(x, y, w, h, _color);
}

void SH1106Display::drawRect(int x, int y, int w, int h)
{
  display.drawRect(x, y, w, h, _color);
}

void SH1106Display::drawXbm(int x, int y, const uint8_t *bits, int w, int h)
{
  display.drawBitmap(x, y, bits, w, h, _color);
}

uint16_t SH1106Display::getTextWidth(const char *str)
{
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

#ifdef DISPLAY_CYRILLIC
void SH1106Display::translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size)
{
  translateUTF8ForDisplay(dest, src, dest_size, true, true);
}
#endif

void SH1106Display::endFrame()
{
  display.display();
}
