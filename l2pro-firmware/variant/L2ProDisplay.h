// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The 3.2" NV3031B panel (QSPI), its LP5814 backlight and the GT911 touch.
// The interface draws a whole frame in memory (l2::Canvas) and push() sends only the rows that changed.
#include <Arduino.h>
#include <helpers/ui/DisplayDriver.h>
#include "../../examples/companion_radio/l2pro/core/Canvas.h"

class L2ProDisplay : public DisplayDriver {
  uint16_t *_frame = nullptr, *_shown = nullptr, *_scratch = nullptr;
  bool _ready = false, _on = false, _all = true, _light_ok = false;
  uint8_t _light_bad = 0;
  uint8_t _rot = 0, _tp_addr = 0, _level = 0;
  uint32_t _tp_woke = 0;      // the touch chip is starting again after its sleep
  int _x = 0, _y = 0;
  const l2::Font* _font = &l2::F18;

  bool initTouch();
  bool light(uint8_t reg, uint8_t v);

public:
  l2::Canvas canvas;

  L2ProDisplay() : DisplayDriver(320, 240) {}
  bool begin();
  uint16_t* scratch() { return _scratch; }
  void rotate(uint8_t r);                  // 0 lying, 1 upright turned left, 2 and 3 the same upside down
  void push();
  uint8_t level() const { return _level; }
  bool fresh() const { return !_all; }     // the panel shows our picture, not what was left in its memory
  bool hasTouch() const { return _tp_addr; }
  uint8_t touchAddress() const { return _tp_addr; }
  bool backlight(uint8_t pwm);             // 0..255; false = the driver did not take it, ask again
  bool touch(int& x, int& y);              // in the coordinates of the canvas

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
