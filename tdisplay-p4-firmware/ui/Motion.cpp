// SPDX-License-Identifier: GPL-3.0-only
#include "Motion.h"
#include <Arduino.h>
#include <Wire.h>
#include <stdlib.h>

namespace l2 {

static TwoWire& bus = Wire1;
static bool wr(uint8_t a, uint8_t r, uint8_t v) { bus.beginTransmission(a); bus.write(r); bus.write(v); return bus.endTransmission() == 0; }
static int rd(uint8_t a, uint8_t r) {
  bus.beginTransmission(a); bus.write(r);
  if (bus.endTransmission(false) != 0 || bus.requestFrom(a, (uint8_t)1) != 1) return -1;
  return bus.read();
}
static bool rdn(uint8_t a, uint8_t r, uint8_t* to, int n) {
  bus.beginTransmission(a); bus.write(r);
  if (bus.endTransmission(false) != 0 || bus.requestFrom(a, (uint8_t)n) != n) return false;
  for (int i = 0; i < n; i++) to[i] = bus.read();
  return true;
}

// ---------------------------------------------------------------- AW86224
// Continuous mode: the chip drives the motor at its own resonance (it follows it, "track") for a number of half
// waves and brakes by itself. No waveform has to be loaded into it.
static constexpr uint8_t AW = 0x58;
static constexpr uint8_t AW_ID = 0x00, AW_PLAYCFG3 = 0x08, AW_PLAYCFG4 = 0x09, AW_CONTCFG6 = 0x1D, AW_CONTCFG7 = 0x1E, AW_CONTCFG8 = 0x1F, AW_CONTCFG9 = 0x20;
static constexpr int F0_HZ = 170;        // the usual small LRA; the chip tracks the real one

bool Haptic::begin() {
  _ok = rd(AW, AW_ID) >= 0;
  if (!_ok) return false;
  wr(AW, AW_ID, 0xAA); delay(3);         // soft reset
  _ok = rd(AW, AW_ID) >= 0;
  Serial.printf("haptic: AW86224 %s\n", _ok ? "ok" : "not found");
  return _ok;
}
bool Haptic::start(uint32_t len_ms) {
  int half = (int)(len_ms * F0_HZ * 2 / 1000); if (half > 255) half = 255;
  bool ok = wr(AW, AW_CONTCFG6, 0x80 | 0x7F)       // track the resonance, first drive at full strength
         && wr(AW, AW_CONTCFG7, 0x5A)               // then a little softer
         && wr(AW, AW_CONTCFG8, 0x04)               // half waves of the first drive
         && wr(AW, AW_CONTCFG9, (uint8_t)half);
  int c = rd(AW, AW_PLAYCFG3);
  ok = ok && c >= 0 && wr(AW, AW_PLAYCFG3, (uint8_t)((c & 0xF8) | 0x04 | 0x02));   // brake by itself, continuous mode
  ok = ok && wr(AW, AW_PLAYCFG4, 0x01);                                            // go
  _on = ok;
  return ok;
}
void Haptic::stop() { if (_on) wr(AW, AW_PLAYCFG4, 0x02); _on = false; }
void Haptic::buzz(Kind k, uint32_t ms) {
  if (!_ok) return;
  stop();
  _len = k == TAP ? 18 : k == MESSAGE ? 90 : 300;
  _left = k == MESSAGE ? 1 : k == ALARM ? 2 : 0;
  if (start(_len)) { _until = ms + _len + 10; _next = ms + _len + 140; }
}
void Haptic::loop(uint32_t ms) {
  if (_on && (int32_t)(ms - _until) >= 0) stop();
  if (!_on && _left && (int32_t)(ms - _next) >= 0) { _left--; if (start(_len)) { _until = ms + _len + 10; _next = ms + _len + 140; } }
}

// ---------------------------------------------------------------- accelerometer
static constexpr uint8_t ICM = 0x68, QMI = 0x6A;

bool Tilt::begin() {
  for (uint8_t a : {ICM, (uint8_t)(ICM + 1)}) {
    wr(a, 0x7F, 0x00);                     // WHO_AM_I is in bank 0, and a restart does not reset the chip
    if (rd(a, 0x00) == 0xEA) {             // ICM20948, bank 0
      _chip = 1; _addr = a;
      wr(a, 0x7F, 0x00);                   // bank 0
      wr(a, 0x06, 0x01);                   // awake, best clock
      wr(a, 0x07, 0x07);                   // accelerometer on, gyroscope off
      break;
    }
  }
  if (!_chip) for (uint8_t a : {QMI, (uint8_t)(QMI + 1)}) {
    if (rd(a, 0x00) == 0x05) {             // QMI8658
      _chip = 2; _addr = a;
      wr(a, 0x02, 0x40);                   // addresses go up by themselves, little endian
      wr(a, 0x03, 0x06);                   // +-2 g, about 120 per second
      wr(a, 0x08, 0x01);                   // accelerometer only
      break;
    }
  }
  Serial.printf("tilt: %s\n", _chip == 1 ? "ICM20948" : _chip == 2 ? "QMI8658" : "not found");
  return _chip != 0;
}
void Tilt::sleep() {
  if (_chip == 1) { wr(_addr, 0x7F, 0x00); wr(_addr, 0x06, 0x41); }        // PWR_MGMT_1: SLEEP; begin() wakes it
  else if (_chip == 2) { wr(_addr, 0x08, 0x00); wr(_addr, 0x02, 0x41); }   // sensors off, then CTRL1 sensorDisable
  _chip = 0;
}
int Tilt::read() {
  uint8_t b[6]; int x, y, z;
  if (_chip == 1) { if (!rdn(_addr, 0x2D, b, 6)) return -1; x = (int16_t)(b[0] << 8 | b[1]); y = (int16_t)(b[2] << 8 | b[3]); z = (int16_t)(b[4] << 8 | b[5]); }
  else if (_chip == 2) { if (!rdn(_addr, 0x35, b, 6)) return -1; x = (int16_t)(b[1] << 8 | b[0]); y = (int16_t)(b[3] << 8 | b[2]); z = (int16_t)(b[5] << 8 | b[4]); }
  else return -1;
  // 1 g = 16384 at +-2 g. Measured by wadamesh on a real board: the chip's +x points to the top of the panel, its +y to the
  // right (TILT_X/TILT_Y flip ours after the swap). The side that points up wins when it clearly does, and the device is not lying flat.
#ifndef TILT_X
#define TILT_X 1
#endif
#ifndef TILT_Y
#define TILT_Y 1
#endif
  std::swap(x, y);
  x *= TILT_X; y *= TILT_Y;
  int ax = abs(x), ay = abs(y);
  if (abs(z) > 13000 || (ax < 9000 && ay < 9000)) return -1;           // flat on a table, or turning
  if (ay > ax * 2) return y > 0 ? 3 : 1;                               // upright, or upside down
  if (ax > ay * 2) return x > 0 ? 2 : 0;                               // lying: picture top at the panel's right (2) or left (0) side
  return -1;
}

}
