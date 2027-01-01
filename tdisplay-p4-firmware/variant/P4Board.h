// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// LILYGO T-Display P4 V1.0: ESP32-P4 (16 MB flash, 32 MB PSRAM), ESP32-C6 for Bluetooth and Wi-Fi, SX1262 or LR2021,
// MIPI-DSI touch screen, L76K, ES8311, BQ27220 battery gauge, ICM20948, AW86224 vibration.
// Power switches, resets, the radio's RESET and DIO1 hang on an XL9535 I2C expander (the registers of a PCA9535).
#include <Arduino.h>
#include <Wire.h>
#include <helpers/ESP32Board.h>
#include <mutex>
#include <esp_system.h>

// bit n of the expander's 16 levels; the board names them IO0..IO7 and IO10..IO17
enum ExpPin : uint8_t { XP_3V3_OFF = 0, XP_ANT_INTERNAL = 1, XP_LCD_RST = 2, XP_TP_RST = 3, XP_TP_INT = 4, XP_ETH_RST = 5, XP_AMP = 6, XP_IMU_INT = 7,
                        XP_USB_PWR = 8, XP_GPS_WAKE = 9, XP_RTC_INT = 10, XP_C6_WAKE = 11, XP_C6_EN = 12, XP_SD_OFF = 13, XP_RADIO_RST = 14, XP_RADIO_DIO1 = 15,
                        XP_SD_PWR = 32 };   // not a pin: the card's power, active low on XP_SD_OFF (Card.cpp says on/off)

class P4Board : public ESP32Board {
  uint16_t _out = 0, _dir = 0xFFFF;
  uint16_t _mv = 0; int16_t _ma = 0; uint8_t _soc = 0xFF;
  uint32_t _mv_at = 0;
  int _mv_adj = 0;
  uint8_t _mv_bad = 0;
  bool _exp_ok = false, _stale = false, _gauge = false;
  bool _wake = false; uint8_t _wake_n = 0;
  uint32_t _bus_at = 0;
  std::recursive_mutex _exp;                 // the task that starts Bluetooth resets the C6 through the expander too
  bool expWrite16(uint8_t reg, uint16_t v);
  void expSync();                            // writes again what it did not take
  void busTrouble();                         // frees the I2C bus, at most every 3 s
  bool gaugeRead(uint8_t reg, uint16_t& v);

public:
  void begin();
  bool expanderOk() const { return _exp_ok; }
  void expSet(ExpPin p, bool high);          // also makes it an output
  void expInput(ExpPin p);
  bool expRead(uint16_t& levels);            // of all 16 pins; false = no answer
  uint16_t expRead() { uint16_t v; return expRead(v) ? v : 0xFFFF; }
  void resetC6();                            // its enable pin is its reset
  static esp_reset_reason_t resetReason();   // our own restarts (see fullRestart) are not watchdog ones
  bool wakePressed();                        // BOOT, the only button: the "Wake" button of the L2 Pro interface
  void antenna(bool external) { expSet(XP_ANT_INTERNAL, !external); }
  uint16_t getBattMilliVolts() override;     // from the BQ27220, 0 = none
  int batteryPercent() const { return _soc <= 100 ? _soc : -1; }    // the gauge's own, -1 = none
  int batteryMilliAmps() const { return _ma; }                       // + charging, - discharging
  bool hasGauge() const { return _gauge; }
  void batteryLoop(bool at_once);            // reads the gauge every 10 s
  void batteryAdjust(int thousandths) { _mv_adj = thousandths; }
  void lightNap(uint32_t ms);                // light sleep until BOOT, the expander's INT or the time is up
  void powerOff() override;                  // everything off; holding BOOT for a second starts it again
  const char* getManufacturerName() const override { return "LILYGO T-Display P4"; }
};
