// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The MIPI-DSI screen of the T-Display P4: 4.1" AMOLED 568 x 1232 (RM69A10, touch GT9895) or 4.05" TFT 540 x 1168 (HI8561,
// with its touch in the same chip; backlight PT4103 on GPIO51). Which one is there is found at the start.
// The interface draws a whole frame in memory (l2::Canvas, two pixels for a point) and push() copies only the rows that
// changed into the frame the DSI controller sends to the panel all the time.
#include <Arduino.h>
#include <helpers/ui/DisplayDriver.h>
#include "../../examples/companion_radio/l2pro/core/Canvas.h"

class P4Display : public DisplayDriver {
public:
  enum Panel : uint8_t { NONE, AMOLED, TFT };
private:
  uint16_t *_frame = nullptr, *_shown = nullptr, *_scratch = nullptr, *_fb = nullptr;
  bool _ready = false, _on = false, _all = true;
  Panel _panel = NONE;
  int _pw = 0, _ph = 0;                       // the panel's pixels, upright
  uint8_t _rot = 3, _level = 0;
  uint8_t _tp_addr = 0;
  uint32_t _tp_woke = 0, _tp_at = 0, _off_at = 0;
  int _x = 0, _y = 0;
  const l2::Font* _font = &l2::F18;

  bool cmd(uint8_t c, const uint8_t* d = nullptr, int n = 0);
  bool sendInit(const uint8_t* t);
  bool link(); void unlink();                 // the DSI link, made anew at every wake
  bool initTouch();
  int rawTouch(int& x, int& y);               // in the panel's pixels, upright; 1 down, 0 up, -1 nothing new
  void copyOut(int y0, int rows);             // rows of the canvas into the panel's frame, turned

public:
  l2::Canvas canvas;

  P4Display() : DisplayDriver(284, 616) {}
  bool begin();
  Panel panel() const { return _panel; }
  uint16_t* scratch() { return _scratch; }
  size_t frameSize() const { return (size_t)_pw * _ph; }   // pixels; scratch() has two of them
  void shutdown();                         // for "off": the link and its supply too
  void rotate(uint8_t r);                  // 3 upright (the default, the panel as it is), 1 upside down; 0 and 2 lying
  uint8_t rotation() const { return _rot; }
  void push();
  uint8_t level() const { return _level; }
  bool fresh() const { return !_all; }     // the panel shows our picture, not what was left in its memory
  bool hasTouch() const { return _tp_addr; }
  uint8_t touchAddress() const { return _tp_addr; }
  bool backlight(uint8_t pwm);             // 0..255 (the AMOLED's own brightness); false = not taken, ask again
  bool touch(int& x, int& y);              // in the points of the canvas

  // DisplayDriver: used by main.cpp for "Loading..." and start-up errors
  bool isOn() override { return _on; }
  void turnOn() override;
  void turnOff() override;
  void clear() override { startFrame(); endFrame(); }
  void startFrame(ColorVal = 0) override { if (_ready) canvas.clear(l2::rgb(0x211711)); }
  void setTextSize(int) override {}
  void setColor(ColorVal) override {}
  void setCursor(int x, int y) override { _x = x; _y = y; }
  void drawTextCentered(int mid_x, int y, const char* s) override;                   // the start: main.cpp says "Loading..."
  void print(const char* s) override { if (_ready) canvas.text(*_font, _x, _y, s, l2::rgb(0xF5EFE0)); }
  void fillRect(int x, int y, int w, int h) override { if (_ready) canvas.fill(x, y, w, h, l2::rgb(0xF5EFE0)); }
  void drawRect(int, int, int, int) override {}
  void drawXbm(int, int, const uint8_t*, int, int) override {}
  uint16_t getTextWidth(const char* s) override { return l2::Canvas::textW(*_font, s); }
  void endFrame() override { if (_ready) { push(); if (!_level) backlight(120); } }
};
