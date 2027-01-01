#pragma once

#include <helpers/ui/RotaryInput.h>
#include <helpers/ui/MomentaryButton.h>

// 5-way joystick or a cross of five buttons with one pin per direction (each switch to GND, internal pull-ups), on a board whose UI
// otherwise has an encoder: it always reports FiveWay, so the encoder UI takes the four directions, and the centre
// push stays the encoder's button (Enter, and the power off / wake combo with Back).
class PinJoystickInput : public RotaryInput {
public:
  PinJoystickInput(int8_t up, int8_t down, int8_t left, int8_t right)
    : _btn{ { up, 1000, true, true, false }, { down, 1000, true, true, false },
            { left, 1000, true, true, false }, { right, 1000, true, true, false } },
      _pin{ up, down, left, right } { }

  bool begin() override {
    if (_ready) return true;
    for (auto& b : _btn) { b.begin(); b.wakeOnChange(); }   // the loop sleeps until an interrupt
    _ready = true;
    return true;
  }
  RotaryInputEvent poll() override { return RotaryInputEvent::None; }   // directions only, never turns
  bool isReady() const override { return _ready; }
  void end() override {
    if (!_ready) return;
    for (int i = 0; i < 4; i++) {
      _btn[i].end();
#ifdef NRF52_PLATFORM
      nrf_gpio_cfg_default(g_ADigitalPinMap[_pin[i]]);   // no pull-up and no input buffer in system off
#else
      pinMode(_pin[i], INPUT);
#endif
    }
    _ready = false;
  }
  RotaryInputMode mode() const override { return RotaryInputMode::FiveWay; }
  void setAxes(bool reverse_ud, bool reverse_lr, bool swap) override { _rev_ud = reverse_ud; _rev_lr = reverse_lr; _swap = swap; }

  uint8_t directions() override {
    if (!_ready) return 0;
    int8_t a = (_btn[0].isPressed() ? 1 : 0) - (_btn[1].isPressed() ? 1 : 0);   // +1 up, -1 down
    int8_t b = (_btn[3].isPressed() ? 1 : 0) - (_btn[2].isPressed() ? 1 : 0);   // +1 right, -1 left
    int8_t v = _swap ? b : a, h = _swap ? a : b;
    if (_rev_ud) v = -v;
    if (_rev_lr) h = -h;
    return (v > 0 ? DIR_UP : 0) | (v < 0 ? DIR_DOWN : 0) | (h > 0 ? DIR_RIGHT : 0) | (h < 0 ? DIR_LEFT : 0);
  }

private:
  MomentaryButton _btn[4];   // up, down, left, right
  int8_t _pin[4];
  bool _ready = false;
  bool _rev_ud = false, _rev_lr = false, _swap = false;
};
