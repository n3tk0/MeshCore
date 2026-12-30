// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Seeed Wio Tracker L2 Pro: ESP32-S3 (16 MB flash, 8 MB PSRAM), SX1262, 3.2" touch screen, L76K, ES8311.
// Power switches, resets and the wake button hang on a PCA9535 I2C expander.
#include <Arduino.h>
#include <Wire.h>
#include <helpers/ESP32Board.h>

enum ExpPin : uint8_t { XP_WAKE = 0, XP_RTC_INT = 1, XP_SD_DET = 2, XP_TP_INT = 3, XP_LCD_CS = 4, XP_LCD_PWR = 5, XP_LCD_RST = 6, XP_GROVE_PWR = 7,
                        XP_TP_RST = 8, XP_GPS_RST = 9, XP_LED = 10, XP_OTG = 11, XP_AMP = 12, XP_GPS_PWR = 13, XP_SD_PWR = 14, XP_BAT_ADC = 15 };

class L2ProBoard : public ESP32Board {
  uint16_t _out = 0, _dir = 0xFFFF;
  uint16_t _mv = 0;
  uint32_t _mv_at = 0;
  int _mv_adj = 0;
  uint8_t _mv_step = 0, _mv_bad = 0;         // 0 nothing, 1 the divider is on, 2 the converter works
  uint32_t _mv_from = 0;
  bool _exp_ok = false, _stale = false;      // _stale: the expander did not take the last levels or directions
  bool _wake = false; uint8_t _wake_bad = 0;
  uint32_t _bus_at = 0;
  bool expWrite16(uint8_t reg, uint16_t v);
  void expSync();                            // writes again what it did not take
  void busTrouble();                         // frees the I2C bus, at most every 3 s
  bool batteryStart(); bool batteryRead(); void batteryEnd(int mv);

public:
  void begin();
  bool expanderOk() const { return _exp_ok; }
  void expSet(ExpPin p, bool high);          // also makes it an output
  void expInput(ExpPin p);
  bool expRead(uint16_t& levels);            // of all 16 pins; false = no answer
  uint16_t expRead() { uint16_t v; return expRead(v) ? v : 0xFFFF; }
  bool wakePressed();
  uint16_t getBattMilliVolts() override;     // the last reading of the ADS1115, 0 = none
  void batteryLoop(bool at_once);            // reads it every 10 s: at once (12 ms), or a step in each call without waiting
  void batteryAdjust(int thousandths) { _mv_adj = thousandths; }
  void powerOff() override;                  // everything off; the User button starts it again
  const char* getManufacturerName() const override { return "Seeed Wio Tracker L2 Pro"; }
};
