// SPDX-License-Identifier: GPL-3.0-only
#include "target.h"
#include <esp_sleep.h>
#include <esp_task_wdt.h>
#include <esp_heap_caps.h>
#include <driver/gpio.h>
#include <esp32-hal-hosted.h>
#include <hal/wdt_hal.h>

SET_LOOP_TASK_STACK_SIZE(16 * 1024);   // the deepest calls here (a Garmin map, the card, a copy put back) come close to 8 KB

static constexpr uint8_t EXP_ADDR = 0x20, GAUGE_ADDR = 0x55;
static constexpr uint32_t BATT_EVERY_MS = 10000;

// What the start does goes out with printf: to UART0 and to the USB-Serial-JTAG, whichever the cable reaches. Serial is UART0 only.

// ---------------------------------------------------------------- a restart
// esp_restart() leaves the MIPI-DSI part of the P4 as it was, and the screen stays dark until the power goes (seen by the
// authors of wadamesh on this board, https://github.com/ALLFATHER-BV/wadamesh, GPL-3.0, as is the way round it): so a restart
// is a reset of the whole chip by the RTC watchdog. It then looks like a hang, so the real reason is kept beside it. After a
// crash the chip is only half reset too: begin() does the rest.
static constexpr uint32_t RESTARTED = 0x50345200;      // the lowest byte: esp_reset_reason_t
RTC_NOINIT_ATTR static uint32_t restart_mark;
static esp_reset_reason_t reset_reason = ESP_RST_UNKNOWN;
static void restartAll(esp_reset_reason_t why) {
  restart_mark = RESTARTED | why;
  wdt_hal_context_t w = RWDT_HAL_CONTEXT_DEFAULT();
  wdt_hal_write_protect_disable(&w);
  wdt_hal_config_stage(&w, WDT_STAGE0, 20000, WDT_STAGE_ACTION_RESET_SYSTEM);   // ticks of the slow clock: 0.1 to 0.6 s
  wdt_hal_enable(&w);
  wdt_hal_write_protect_enable(&w);
  for (;;) ;
}
static void fullRestart() { restartAll(ESP_RST_SW); }
esp_reset_reason_t P4Board::resetReason() { return reset_reason; }

// ---------------------------------------------------------------- the ESP32-C6
// ESP-Hosted restarts the P4 when the C6 does not answer. A C6 with other firmware (older boards came with ESP-AT) would
// make that a circle of restarts. Here it costs one restart and then only Bluetooth and Wi-Fi: after a start that ended inside
// hostedInit*(), by that restart or by our watchdog, the next one leaves the C6 alone. The one after it tries again.
extern P4Board board;
static constexpr uint32_t C6_MARK = 0x43365452;
RTC_NOINIT_ATTR static uint32_t c6_mark, c6_tries;
static bool c6_off = false;
static bool startC6(bool (*real)()) {
  if (hostedIsInitialized()) return real();
  if (c6_off) return false;
  c6_tries = 1;
  board.resetC6();                       // ESP-Hosted wants a C6 that has just started; its own reset pin (GPIO54) goes nowhere here
  printf("C6: starting\n");
  bool ok = real();
  c6_tries = 0;
  if (!ok) c6_off = true;                // until the next start
  printf("C6: %s\n", ok ? "ok" : "failed");
  return ok;
}
extern "C" {
bool __real_hostedInitBLE(); bool __real_hostedInitWiFi();
bool __wrap_hostedInitBLE() { return startC6(__real_hostedInitBLE); }
bool __wrap_hostedInitWiFi() { return startC6(__real_hostedInitWiFi); }
}

// A restart in the middle of a reading leaves a chip that still holds SDA low and waits for its clock: nobody could
// speak on the bus until the battery is taken out. Nine clocks by hand let it finish.
static void freeBus(int sda, int scl) {
  pinMode(sda, INPUT_PULLUP);
  digitalWrite(scl, HIGH); pinMode(scl, OUTPUT_OPEN_DRAIN | PULLUP);
  delayMicroseconds(10);
  if (digitalRead(sda)) return;
  for (int i = 0; i < 9 && !digitalRead(sda); i++) {
    digitalWrite(scl, LOW); delayMicroseconds(10);
    digitalWrite(scl, HIGH); delayMicroseconds(10);
  }
  digitalWrite(scl, LOW); delayMicroseconds(5);                       // and a stop
  digitalWrite(sda, LOW); pinMode(sda, OUTPUT_OPEN_DRAIN | PULLUP); delayMicroseconds(5);
  digitalWrite(scl, HIGH); delayMicroseconds(10);
  digitalWrite(sda, HIGH); delayMicroseconds(10);
}
void P4Board::busTrouble() {
  uint32_t ms = millis();
  if (_bus_at && ms - _bus_at < 3000) return;
  _bus_at = ms ? ms : 1;
  Wire.end();
  freeBus(PIN_BOARD_SDA, PIN_BOARD_SCL);
  Wire.begin(PIN_BOARD_SDA, PIN_BOARD_SCL, 400000);
  Wire.setTimeOut(50);
  Serial.println("I2C: started again");
}

bool P4Board::expWrite16(uint8_t reg, uint16_t v) {
  for (int i = 0; i < 2; i++) {
    Wire.beginTransmission(EXP_ADDR);
    Wire.write(reg); Wire.write((uint8_t)v); Wire.write((uint8_t)(v >> 8));   // the register pair auto-increments
    if (Wire.endTransmission() == 0) return true;
    if (!i) busTrouble();
  }
  return false;
}
void P4Board::expSync() { if (_stale) _stale = !(expWrite16(2, _out) && expWrite16(6, _dir)); }

void P4Board::begin() {
  reset_reason = esp_reset_reason();
  if ((restart_mark & ~0xFFu) == RESTARTED && reset_reason != ESP_RST_POWERON) reset_reason = (esp_reset_reason_t)(restart_mark & 0xFF);
  else if (reset_reason == ESP_RST_SW || reset_reason == ESP_RST_PANIC || reset_reason == ESP_RST_INT_WDT || reset_reason == ESP_RST_TASK_WDT) restartAll(reset_reason);
  restart_mark = 0;
  esp_register_shutdown_handler(fullRestart);          // the first one registered runs last
  if (c6_mark != C6_MARK) { c6_mark = C6_MARK; c6_tries = 0; }
  if (c6_tries) { c6_off = true; c6_tries = 0; }
  printf("\nT-Display P4: start, reset reason %d, chip revision %d%s\n", (int)resetReason(), (int)ESP.getChipRevision(), c6_off ? ", without the C6" : "");
  esp_task_wdt_config_t wdt = { .timeout_ms = 90000, .idle_core_mask = 0, .trigger_panic = true };
  esp_task_wdt_reconfigure(&wdt);   // a hang restarts the device; UITask::begin() makes it shorter. The start may format two file systems.
  enableLoopWDT();
  freeBus(PIN_BOARD_SDA, PIN_BOARD_SCL);
  freeBus(PIN_BOARD_SDA2, PIN_BOARD_SCL2);
  ESP32Board::begin();   // starts Wire on PIN_BOARD_SDA / SCL
  Wire.setClock(400000);
  Wire.setTimeOut(50);
  Wire1.begin(PIN_BOARD_SDA2, PIN_BOARD_SCL2, 400000);
  Wire1.setTimeOut(50);
  // message texts, vectors and the like go to the PSRAM; the internal RAM is for the stacks and the link to the C6
  heap_caps_malloc_extmem_enable(64);
  pinMode(PIN_USER_BTN, INPUT_PULLUP);
  pinMode(PIN_EXP_INT, INPUT_PULLUP);

  // Levels first, directions after: nothing switches on for a moment by itself. LILYGO: the 3.3 V switch (active low)
  // must stay on, or some chips do not come out of reset and the P4 may stay in its download mode; the USB PHY stays
  // powered, without it the P4 draws some 20 mA more. The C6 waits in reset until the radio code starts it.
  _out = 1 << XP_ANT_INTERNAL | 1 << XP_USB_PWR | 1 << XP_LCD_RST | 1 << XP_TP_RST | 1 << XP_SD_OFF;   // the GPS sleeps until the GPS code wakes it
  _dir = 1 << XP_TP_INT | 1 << XP_IMU_INT | 1 << XP_RTC_INT | 1 << XP_C6_WAKE | 1 << XP_RADIO_DIO1;   // the only inputs
  for (int i = 0; i < 3 && !_exp_ok; i++) {
    if (i) { delay(50); _bus_at = 0; }
    _exp_ok = expWrite16(2, _out) && expWrite16(4, 0) && expWrite16(6, _dir);
  }
  printf("expander: %s\n", _exp_ok ? "ok" : "not found");
  // The 5 V switch off and on, and it stays on: wadamesh found the AMOLED dark without it. LILYGO calls it the sound's.
  delay(200);
  expSet(XP_AMP, true);
  delay(200);
  expSet(XP_C6_EN, true);
  hostedSetPins(18, 19, 14, 15, 16, 17, 54);
  uint16_t v;
  _gauge = gaugeRead(0x08, v);
  batteryLoop(true);
}

void P4Board::resetC6() { expSet(XP_C6_EN, false); delay(50); expSet(XP_C6_EN, true); }

void P4Board::expSet(ExpPin p, bool high) {
  std::lock_guard<std::recursive_mutex> l(_exp);
  if (p == XP_SD_PWR) { p = XP_SD_OFF; high = !high; }
  uint16_t o = high ? _out | 1 << p : _out & ~(1 << p), d = _dir & ~(1 << p);
  if (_stale) { _out = o; _dir = d; expSync(); return; }
  if (o != _out) { _out = o; _stale |= !expWrite16(2, o); }
  if (d != _dir) { _dir = d; _stale |= !expWrite16(6, d); }
}
void P4Board::expInput(ExpPin p) {
  std::lock_guard<std::recursive_mutex> l(_exp);
  if (p == XP_SD_PWR) p = XP_SD_OFF;
  uint16_t d = _dir | 1 << p;
  if (_stale) { _dir = d; expSync(); }
  else if (d != _dir) { _dir = d; _stale = !expWrite16(6, d); }
}

bool P4Board::expRead(uint16_t& v) {
  std::lock_guard<std::recursive_mutex> l(_exp);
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
// BOOT is a GPIO: three equal readings in a row, a few milliseconds apart
bool P4Board::wakePressed() {
  bool d = digitalRead(PIN_USER_BTN) == LOW;
  if (d == _wake) _wake_n = 0;
  else if (++_wake_n >= 3) { _wake = d; _wake_n = 0; }
  return _wake;
}

// TI BQ27220: the standard commands are 16-bit little endian registers
bool P4Board::gaugeRead(uint8_t reg, uint16_t& v) {
  Wire.beginTransmission(GAUGE_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(GAUGE_ADDR, (uint8_t)2) != 2) return false;
  v = Wire.read(); v |= Wire.read() << 8;
  return true;
}
void P4Board::batteryLoop(bool at_once) {
  uint32_t ms = millis();
  if (!at_once && _mv_at && ms - _mv_at < BATT_EVERY_MS) return;
  _mv_at = ms ? ms : 1;
  uint16_t mv, ma, soc;
  if (gaugeRead(0x08, mv) && mv >= 2000 && mv <= 5000) {
    _mv = _mv ? (_mv * 3 + mv + 2) / 4 : mv; _mv_bad = 0; _gauge = true;
    if (gaugeRead(0x0C, ma)) _ma = (int16_t)ma;
    if (gaugeRead(0x2C, soc) && soc <= 100) _soc = soc;
  } else if (++_mv_bad >= 3) { _mv = 0; _soc = 0xFF; _mv_bad = 3; }        // one bad reading does not empty the battery
}
uint16_t P4Board::getBattMilliVolts() {
  if (!_mv_at || millis() - _mv_at > 3 * BATT_EVERY_MS) batteryLoop(true);     // the first one, or nobody calls batteryLoop() now
  return _mv + _mv * _mv_adj / 1000;
}

// ESP32Board::sleep() waits on a DIO1 pin, and ours is on the expander: here BOOT and the expander's INT (a packet, the
// touch, the C6) end a light sleep, or the timer. The C6 keeps Bluetooth going meanwhile; what it sends waits for us.
void P4Board::lightNap(uint32_t ms) {
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  gpio_wakeup_enable((gpio_num_t)PIN_USER_BTN, GPIO_INTR_LOW_LEVEL);
  gpio_wakeup_enable((gpio_num_t)PIN_EXP_INT, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_sleep_enable_timer_wakeup(ms * 1000ULL);
  esp_light_sleep_start();
  gpio_wakeup_disable((gpio_num_t)PIN_USER_BTN);
  gpio_wakeup_disable((gpio_num_t)PIN_EXP_INT);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
}

// LILYGO warns that after a deep sleep the P4 may start in its download mode, and BOOT is not one of the pins that
// can wake it from there. So "off" is a light sleep with everything else switched off, until BOOT is held for a second.
void P4Board::powerOff() {
#ifdef DISPLAY_CLASS
  display.shutdown();                                              // done already when it comes from the UI, not from main.cpp's halt()
#endif
  radio_driver.powerOff();
  _out &= ~(1 << XP_AMP | 1 << XP_GPS_WAKE); _out |= 1 << XP_SD_OFF; _out &= ~(1 << XP_LCD_RST | 1 << XP_TP_RST);
  _dir &= ~(1 << XP_C6_EN); _out &= ~(1 << XP_C6_EN);              // the C6 in reset
  expWrite16(2, _out); expWrite16(6, _dir);
  for (int i = 0; i < 300 && digitalRead(PIN_USER_BTN) == LOW; i++) delay(10);       // let go first
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  // still down (pressed by something in a bag, or stuck): it would start again at once. Asleep until it is let go.
  while (digitalRead(PIN_USER_BTN) == LOW) {
    esp_task_wdt_reset();
    esp_sleep_enable_timer_wakeup(1000000);
    esp_light_sleep_start();
  }
  for (;;) {
    gpio_wakeup_enable((gpio_num_t)PIN_USER_BTN, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_task_wdt_reset();
    esp_sleep_enable_timer_wakeup(20ULL * 1000000);                  // the watchdog
    esp_light_sleep_start();
    uint32_t t = millis();
    while (digitalRead(PIN_USER_BTN) == LOW) { if (millis() - t > 1000) esp_restart(); delay(10); }
  }
}
