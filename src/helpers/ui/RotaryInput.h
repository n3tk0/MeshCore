#pragma once

#include <Arduino.h>

enum class RotaryInputEvent : uint8_t {
  None,
  Next,
  Prev,
};

// what is on the two encoder pins: a rotary encoder, two push buttons to GND (previous / next),
// or a 5-way joystick whose up/down and left/right switches each drive one pin to 3.3 V, to GND
// or leave it floating (FiveWay). Detect accepts all three and settles on whichever is used first.
enum class RotaryInputMode : uint8_t {
  Detect,
  Encoder,
  Buttons,
  FiveWay,
};

// directions held now (FiveWay), as bits
enum : uint8_t { DIR_UP = 1, DIR_DOWN = 2, DIR_LEFT = 4, DIR_RIGHT = 8 };

class RotaryInput {
public:
  virtual ~RotaryInput() = default;

  virtual bool begin() = 0;
  virtual RotaryInputEvent poll() = 0;
  virtual bool isReady() const = 0;
  virtual void end() { }   // release pins/interrupts, e.g. before system off
  virtual void setReverse(bool reverse) { }
  virtual void setStepsPerDetent(uint8_t steps) { }
  virtual void setMode(RotaryInputMode mode) { }
  virtual RotaryInputMode mode() const { return RotaryInputMode::Encoder; }
  virtual uint8_t directions() { return 0; }   // FiveWay: DIR_* bits held now, after the axis settings
  virtual void setAxes(bool reverse_ud, bool reverse_lr, bool swap) { }
};
