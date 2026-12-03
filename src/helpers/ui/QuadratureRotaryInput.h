#pragma once

#include <Arduino.h>
#include <helpers/ui/RotaryInput.h>
#include <helpers/ui/NavButtonDecoder.h>

// Mechanical quadrature encoder wired directly to two GPIOs (common pin to GND,
// internal pull-ups). Edges are decoded in interrupts with a transition table,
// so bounce is rejected and steps are not lost while the main loop is busy.
// The same two pins also take:
// - two push buttons to GND (mode Buttons: A = previous, B = next, plus Enter and Back = 4 buttons)
// - a 5-way joystick (mode FiveWay): each axis switch has its common to the pin through 1 kOhm,
//   one end to 3.3 V and the other to GND, so a pin is driven high, driven low or floating.
// Every ~5 ms in FiveWay (or every 100 ms idle probe otherwise) each pin is read with pull-up and
// pull-down: both 1 = driven high (up / right), which neither an encoder nor GND buttons ever do,
// switching to FiveWay. Only one instance is supported.
class QuadratureRotaryInput : public RotaryInput {
public:
  QuadratureRotaryInput(int8_t pin_a, int8_t pin_b, uint8_t steps_per_detent = 4, bool reverse = false)
    : _pin_a(pin_a), _pin_b(pin_b), _steps_per_detent(steps_per_detent ? steps_per_detent : 4), _reverse(reverse) { }

  bool begin() override;
  RotaryInputEvent poll() override;
  bool isReady() const override { return _ready; }
  void end() override;  // detach interrupts and drop pull-ups
  void setReverse(bool reverse) override { _reverse = reverse; }
  void setStepsPerDetent(uint8_t steps) override {
    if (steps == 0) return;
    _steps_per_detent = steps;   // single byte, read by the ISR
    _accum = 0;
  }
  void setMode(RotaryInputMode mode) override;
  uint8_t directions() override;
  void setAxes(bool reverse_ud, bool reverse_lr, bool swap) override { _rev_ud = reverse_ud; _rev_lr = reverse_lr; _swap = swap; }
  RotaryInputMode mode() const override { return (RotaryInputMode)_mode; }

private:
  static void onEdge();
  void handleEdge();
  uint8_t readState() const;
  static int8_t triState(int8_t pin);   // +1 driven high, -1 driven low, 0 floating (pull-up, then pull-down)
  void enterFiveWay();
  void attachEdges();
  void detachEdges();

  int8_t _pin_a, _pin_b;
  uint8_t _steps_per_detent;
  bool _reverse;
  bool _ready = false;

  volatile uint8_t _state = 0x03;
  volatile int8_t _accum = 0;
  // written only by the ISR, read by poll(); single-byte counters need no IRQ masking
  volatile uint8_t _fwd_count = 0, _back_count = 0;
  uint8_t _fwd_seen = 0, _back_seen = 0;
  volatile uint32_t _last_edge = 0;   // millis() of the last encoder edge (the probe waits for quiet)
  volatile bool _probing = false;     // ignores synthetic pin edges during triState() without masking BLE IRQs
  bool _edges = false;                // the edge interrupts are attached
  bool _rev_ud = false, _rev_lr = false, _swap = false;
  uint32_t _sample_ms = 0, _probe_ms = 0;
  uint8_t _probe_hits = 0;
  NavButtonDecoder _buttons;
  struct Axis { int8_t cand = 0, stable = 0; uint8_t n = 0; } _ax[2];   // debounced state of pin A (up/down) and B (left/right)
  uint8_t _mode = (uint8_t)RotaryInputMode::Encoder;   // changed only from the main loop

  static QuadratureRotaryInput* _instance;
};
