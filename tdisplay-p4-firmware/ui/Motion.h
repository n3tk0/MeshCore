// SPDX-License-Identifier: GPL-3.0-only
// T-Display P4 only: the vibration motor (AW86224) and the accelerometer that turns the picture (ICM20948, on some
// boards a QMI8658). Both on the second I2C bus (20/21), both written from the datasheets' register maps.
#pragma once
#include <stdint.h>

namespace l2 {

class Haptic {
public:
  enum Kind { TAP = 0, MESSAGE = 1, ALARM = 2 };
  bool begin();
  void buzz(Kind k, uint32_t ms);       // does not wait: loop() ends it
  void loop(uint32_t ms);
  bool present() const { return _ok; }
private:
  bool start(uint32_t len_ms);
  void stop();
  bool _ok = false, _on = false;
  uint8_t _left = 0;                    // more pulses of a message
  uint32_t _until = 0, _next = 0;
  uint16_t _len = 0;
};

class Tilt {
public:
  bool begin();
  // the rotation (as Settings::rotation) the device is held in now, -1 = lying flat or moving: keep what it is
  int read();
  void sleep();                          // before "off": its supply stays on
  bool present() const { return _chip != 0; }
private:
  uint8_t _chip = 0, _addr = 0;          // 1 ICM20948, 2 QMI8658
};

}
