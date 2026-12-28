#pragma once

#include "DisplayDriver.h"
#include <Wire.h>
#include <Adafruit_GFX.h>
#define SSD1306_NO_SPLASH
#include <Adafruit_SSD1306.h>
#include <helpers/RefCountedDigitalPin.h>
#include "TextFont.h"

#ifndef PIN_OLED_RESET
  #define PIN_OLED_RESET        21 // Reset pin # (or -1 if sharing Arduino reset pin)
#endif

#ifndef DISPLAY_ADDRESS
  #define DISPLAY_ADDRESS   0x3C
#endif

#ifdef DISPLAY_CYRILLIC
#include "AdafruitGfxUtf8.h"
#endif

#if defined(PIN_OLED_CS) != defined(PIN_OLED_DC)
  #error "SPI OLED requires both PIN_OLED_CS and PIN_OLED_DC"
#endif

class SSD1306Display : public DisplayDriver {
#ifdef DISPLAY_CYRILLIC
  AdafruitGfxUtf8<Adafruit_SSD1306> display;
  uint8_t _text_size = 1;
#else
  Adafruit_SSD1306 display;
#endif
  bool _isOn;
  uint8_t _color;
  uint8_t _contrast = 0xCF;   // the Adafruit init values, applied again after a re-init
  uint8_t _dim = 0;
  RefCountedDigitalPin* _peripher_power;
  uint32_t _sent_hash = 0;        // what the panel shows (0 = not known): an unchanged frame is not sent again
  unsigned long _sent_at = 0;
  bool _need_reinit = false;      // an I2C error while sending: the panel may have lost its setup
  unsigned long _reinit_at = 0;   // when it was last set up again for that (0 = never)
  bool _flipped = false;          // the user's 180 degrees, applied again by begin()

  bool i2c_probe(TwoWire& wire, uint8_t addr);
  void applyDrive();
public:
  SSD1306Display(RefCountedDigitalPin* peripher_power=NULL) : DisplayDriver(128, 64), 
#if defined(PIN_OLED_CS) && defined(PIN_OLED_DC)
      display(128, 64, &SPI, PIN_OLED_DC, PIN_OLED_RESET, PIN_OLED_CS),
#else
      display(128, 64, &Wire, PIN_OLED_RESET),
#endif
      _peripher_power(peripher_power)
  {
    _isOn = false; 
  }
  bool begin();

  bool isOn() override { return _isOn; }
  void turnOn() override;
  void turnOff() override;
  void setContrast(uint8_t level) override;
  void setDim(uint8_t level) override;
  void setFlipped(bool flip) override {
    _flipped = flip;   // begin() sets it again after a re-init
#ifdef DISPLAY_ROTATION
    const uint8_t base = DISPLAY_ROTATION;
#else
    const uint8_t base = 0;
#endif
    display.setRotation((base + (flip ? 2 : 0)) & 3);
  }
  void clear() override;
  void startFrame(ColorVal bkg = UIColor::window_bkg) override;
  void setTextSize(int sz) override;
#ifdef DISPLAY_CYRILLIC
  void setTextFont(const TextFont* font) override;
#endif
  void setColor(ColorVal c) override;
  void setCursor(int x, int y) override;
  void print(const char* str) override;
  void fillRect(int x, int y, int w, int h) override;
  void drawRect(int x, int y, int w, int h) override;
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override;
  uint16_t getTextWidth(const char* str) override;
#ifdef DISPLAY_CYRILLIC
  void translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size) override;
#endif
  void endFrame() override;
};
