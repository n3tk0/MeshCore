// SPDX-License-Identifier: GPL-3.0-only
#include "target.h"
#include <esp_sleep.h>
#include <esp_task_wdt.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/usb_serial_jtag_reg.h>
#include <esp_heap_caps.h>

SET_LOOP_TASK_STACK_SIZE(12 * 1024);   // 8 KB is Arduino's; the deepest calls here (a Garmin map, the card, a copy put back) come close to that

static constexpr uint8_t EXP_ADDR = 0x21, ADC_ADDR = 0x48;
static constexpr uint32_t BATT_EVERY_MS = 10000;

// A restart in the middle of a reading leaves a chip that still holds SDA low and waits for its clock: nobody could
// speak on the bus until the battery is taken out. Nine clocks by hand let it finish.
static void freeBus() {
  pinMode(PIN_BOARD_SDA, INPUT_PULLUP);
  digitalWrite(PIN_BOARD_SCL, HIGH); pinMode(PIN_BOARD_SCL, OUTPUT_OPEN_DRAIN | PULLUP);
  delayMicroseconds(10);
  if (digitalRead(PIN_BOARD_SDA)) return;
  for (int i = 0; i < 9 && !digitalRead(PIN_BOARD_SDA); i++) {
    digitalWrite(PIN_BOARD_SCL, LOW); delayMicroseconds(10);
    digitalWrite(PIN_BOARD_SCL, HIGH); delayMicroseconds(10);
  }
  digitalWrite(PIN_BOARD_SCL, LOW); delayMicroseconds(5);                       // and a stop
  digitalWrite(PIN_BOARD_SDA, LOW); pinMode(PIN_BOARD_SDA, OUTPUT_OPEN_DRAIN | PULLUP); delayMicroseconds(5);
  digitalWrite(PIN_BOARD_SCL, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_BOARD_SDA, HIGH); delayMicroseconds(10);
}
void L2ProBoard::busTrouble() {
  uint32_t ms = millis();
  if (_bus_at && ms - _bus_at < 3000) return;
  _bus_at = ms ? ms : 1;
  Wire.end();
  freeBus();
  Wire.begin(PIN_BOARD_SDA, PIN_BOARD_SCL);
  Wire.setTimeOut(50);
  Serial.println("I2C: started again");
}

bool L2ProBoard::expWrite16(uint8_t reg, uint16_t v) {
  for (int i = 0; i < 2; i++) {
    Wire.beginTransmission(EXP_ADDR);
    Wire.write(reg); Wire.write((uint8_t)v); Wire.write((uint8_t)(v >> 8));   // the register pair auto-increments
    if (Wire.endTransmission() == 0) return true;
    if (!i) busTrouble();
  }
  return false;
}
void L2ProBoard::expSync() { if (_stale) _stale = !(expWrite16(2, _out) && expWrite16(6, _dir)); }

static RTC_DATA_ATTR bool off_held;     // switched off with User still down: it first has to be let go

static void sleepUntilUser(bool down) {
  rtc_gpio_pullup_en((gpio_num_t)PIN_USER_BTN);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_USER_BTN, down ? 0 : 1);
  esp_deep_sleep_start();
}

void L2ProBoard::begin() {
  if (off_held) {
    off_held = false;
    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0) { delay(100); sleepUntilUser(true); }      // let go only now: off, as was wanted
  }
  if (GET_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG, RTC_CNTL_SW_HW_USB_PHY_SEL)) {      // the port was a disk before the restart: back to the log and flashing
    CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG, RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL | RTC_CNTL_USB_PAD_ENABLE);
    SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
  }
  esp_task_wdt_init(90, true);     // a hang restarts the device; UITask::begin() makes it shorter. The start may format two file systems.
  enableLoopWDT();
  for (int p : {P_LORA_NSS, PIN_USER_BTN}) { rtc_gpio_hold_dis((gpio_num_t)p); rtc_gpio_deinit((gpio_num_t)p); }   // powerOff() left them so; held, the radio would not answer
  freeBus();
  ESP32Board::begin();   // starts Wire on PIN_BOARD_SDA / SCL
  Wire.setTimeOut(50);
  // message texts, vectors and the like go to the PSRAM; the internal RAM is for Bluetooth and the stacks
  heap_caps_malloc_extmem_enable(64);
  pinMode(PIN_USER_BTN, INPUT_PULLUP);
  pinMode(PIN_EXP_INT, INPUT_PULLUP);

  // levels first, directions after: nothing switches on for a moment by itself
  _out = 1 << XP_LCD_CS | 1 << XP_LCD_RST;                       // LCD CS and reset idle high, all power switches off
  _dir = 1 << XP_WAKE | 1 << XP_RTC_INT | 1 << XP_SD_DET | 1 << XP_TP_INT;   // the only inputs
  for (int i = 0; i < 3 && !_exp_ok; i++) {
    if (i) { delay(50); _bus_at = 0; }
    _exp_ok = expWrite16(2, _out) && expWrite16(4, 0) && expWrite16(6, _dir);
  }
  if (!_exp_ok) Serial.println("PCA9535 not found");
}

void L2ProBoard::expSet(ExpPin p, bool high) {
  uint16_t o = high ? _out | 1 << p : _out & ~(1 << p), d = _dir & ~(1 << p);
  if (_stale) { _out = o; _dir = d; expSync(); return; }
  if (o != _out) { _out = o; _stale |= !expWrite16(2, o); }
  if (d != _dir) { _dir = d; _stale |= !expWrite16(6, d); }
}
void L2ProBoard::expInput(ExpPin p) {
  uint16_t d = _dir | 1 << p;
  if (_stale) { _dir = d; expSync(); }
  else if (d != _dir) { _dir = d; _stale = !expWrite16(6, d); }
}

bool L2ProBoard::expRead(uint16_t& v) {
  for (int i = 0; i < 2; i++) {
    Wire.beginTransmission(EXP_ADDR);
    Wire.write((uint8_t)0);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom(EXP_ADDR, (uint8_t)2) == 2) {
      v = Wire.read(); v |= Wire.read() << 8;
      expSync();
      return true;
    }
    if (!i) busTrouble();
  }
  return false;
}
// An error on the bus is not a finger that lets go: the held button would end by itself. Only many in a row count.
bool L2ProBoard::wakePressed() {
  uint16_t v;
  if (!_exp_ok) return false;
  if (expRead(v)) { _wake = !(v & 1 << XP_WAKE); _wake_bad = 0; }
  else if (++_wake_bad > 5) { _wake = false; _wake_bad = 6; }
  return _wake;
}

// one conversion of AIN0 (+-4.096 V, 128 per second); the battery comes through a 1:2 divider
bool L2ProBoard::batteryStart() {
  Wire.beginTransmission(ADC_ADDR);
  Wire.write(1); Wire.write(0xC3); Wire.write(0x83);
  return Wire.endTransmission() == 0;
}
bool L2ProBoard::batteryRead() {
  Wire.beginTransmission(ADC_ADDR);
  Wire.write((uint8_t)0);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(ADC_ADDR, (uint8_t)2) != 2) { batteryEnd(0); return false; }
  int32_t raw = Wire.read() << 8; raw = (int16_t)(raw | Wire.read());
  batteryEnd(raw > 0 ? raw / 4 : 0);     // 0.125 mV per step, times two
  return true;
}
void L2ProBoard::batteryEnd(int mv) {
  expSet(XP_BAT_ADC, false);
  _mv_step = 0;
  uint32_t now = millis(); _mv_at = now ? now : 1;
  if (mv >= 2000 && mv <= 5000) { _mv = _mv ? (_mv * 3 + mv + 2) / 4 : mv; _mv_bad = 0; }
  else if (++_mv_bad >= 3) { _mv = 0; _mv_bad = 3; }        // one bad reading does not empty the battery
}
void L2ProBoard::batteryLoop(bool at_once) {
  uint32_t ms = millis();
  if (!_mv_step) {
    if (_mv_at && ms - _mv_at < BATT_EVERY_MS) return;
    expSet(XP_BAT_ADC, true);
    _mv_step = 1; _mv_from = ms;
  }
  if (_mv_step == 1) {
    if (at_once) delay(3); else if (ms - _mv_from < 4) return;
    if (!batteryStart()) { batteryEnd(0); return; }
    _mv_step = 2; _mv_from = millis();
    if (!at_once) return;
  }
  if (at_once) delay(9); else if (ms - _mv_from < 10) return;
  batteryRead();
}
uint16_t L2ProBoard::getBattMilliVolts() {
  if (!_mv_at || millis() - _mv_at > 3 * BATT_EVERY_MS) batteryLoop(true);     // the first one, or nobody calls batteryLoop() now
  return _mv + _mv * _mv_adj / 1000;
}

void L2ProBoard::powerOff() {
  radio_driver.powerOff();                         // it hangs on the battery, not on a switch
  digitalWrite(P_LORA_NSS, HIGH); rtc_gpio_hold_en((gpio_num_t)P_LORA_NSS);     // selected by chance it would wake up
  // the second port (GPS, SD, amplifier) first, then the screen
  _out &= 0x00FF; expWrite16(2, _out);
  _out = 0; expWrite16(2, _out);
  for (int i = 0; i < 300 && digitalRead(PIN_USER_BTN) == LOW; i++) delay(10);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);   // light sleep leaves a timer behind
  off_held = digitalRead(PIN_USER_BTN) == LOW;             // pressed by something in a bag, or stuck: it would start again at once
  sleepUntilUser(!off_held);
}
