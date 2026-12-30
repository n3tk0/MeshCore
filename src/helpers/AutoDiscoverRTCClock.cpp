#include "AutoDiscoverRTCClock.h"
#include "RTClib.h"
#include <Melopero_RV3028.h>
#include "RTC_RX8130CE.h"
#include "I2CHealth.h"

static RTC_DS3231 rtc_3231;
static bool ds3231_success = false;

static Melopero_RV3028 rtc_rv3028;
static bool rv3028_success = false;

static RTC_PCF8563 rtc_8563;
static bool rtc_8563_success = false;

static RTC_RX8130CE rtc_8130;
static bool rtc_8130_success = false;

#define DS3231_ADDRESS   0x68
#define RV3028_ADDRESS   0x52
#define PCF8563_ADDRESS  0x51
#define RX8130CE_ADDRESS 0x32

bool autoRtcFound() {
  return ds3231_success || rv3028_success || rtc_8563_success || rtc_8130_success;
}

bool AutoDiscoverRTCClock::i2c_probe(TwoWire& wire, uint8_t addr) {
  I2CProbeResult r = i2cProbe(wire, addr);
  // on a stuck bus every probe fails at once: that is the bus, not these addresses
  if (i2cBusStuck(wire)) i2cSetBusStuck(wire);
  else if (r == I2C_PROBE_TIMEOUT) i2cListDevice(addr, NULL, I2C_DEV_OFF_BOOT_TIMEOUT);
  return r == I2C_PROBE_ACK;
}

void AutoDiscoverRTCClock::begin(TwoWire& wire) {
  #ifdef DISABLE_RTC_AUTODISCOVERY
  // Boards without an RTC can skip the probes. Falls back to _fallback. (On nRF52 the probes have a
  // timeout: a faulty bus no longer hangs the boot, see I2CHealth.h.)
  return;
  #endif

  #if !defined(DISABLE_DS3231_PROBE)
  if (i2c_probe(wire, DS3231_ADDRESS)) {
    ds3231_success = rtc_3231.begin(&wire);
    i2cListDevice(DS3231_ADDRESS, "DS3231", ds3231_success ? I2C_DEV_OK : I2C_DEV_OFF_INIT_FAILED);
  }
  #endif

  if (i2c_probe(wire, RV3028_ADDRESS)) {
    rtc_rv3028.initI2C(wire);
    rtc_rv3028.writeToRegister(0x35, 0x00);
    rtc_rv3028.writeToRegister(0x37, 0xB4); // Direct Switching Mode (DSM): when VDD < VBACKUP, switchover occurs from VDD to VBACKUP
    rtc_rv3028.set24HourMode(); // Set the device to use the 24hour format (default) instead of the 12 hour format
    rv3028_success = true;
    i2cListDevice(RV3028_ADDRESS, "RV3028", I2C_DEV_OK);
  }

  if (i2c_probe(wire, PCF8563_ADDRESS)) {
    MESH_DEBUG_PRINTLN("PCF8563: Found");
    rtc_8563_success = rtc_8563.begin(&wire);
    i2cListDevice(PCF8563_ADDRESS, "PCF8563", rtc_8563_success ? I2C_DEV_OK : I2C_DEV_OFF_INIT_FAILED);
  }

  if (i2c_probe(wire, RX8130CE_ADDRESS)) {
    MESH_DEBUG_PRINTLN("RX8130CE: Found");
    rtc_8130.begin(&wire);
    rtc_8130_success = true;
    i2cListDevice(RX8130CE_ADDRESS, "RX8130CE", I2C_DEV_OK);
    MESH_DEBUG_PRINTLN("RX8130CE: Initialized");
  }
}

static uint32_t readRV3028() {
  return DateTime(rtc_rv3028.getYear(), rtc_rv3028.getMonth(), rtc_rv3028.getDate(),
                  rtc_rv3028.getHour(), rtc_rv3028.getMinute(), rtc_rv3028.getSecond()).unixtime();
}

uint32_t AutoDiscoverRTCClock::getCurrentTime() {
  if (ds3231_success) {
    return rtc_3231.now().unixtime();
  }

  if (rv3028_success) {
    // the Melopero driver reads each field with its own I2C transfer, so a read across a minute/hour/day
    // change can be torn (12:00:59 -> 12:00:00). Two reads that agree (or are 1 s apart) are whole.
    uint32_t a = readRV3028();
    uint32_t b = readRV3028();
    return (b == a || b == a + 1) ? b : readRV3028();
  }

  if (rtc_8563_success) {
    return rtc_8563.now().unixtime();
  }

  if (rtc_8130_success) {
    MESH_DEBUG_PRINTLN("RX8130CE: Reading time");
    uint32_t t = rtc_8130.unixtime();   // 0 = I2C read failed
    if (t != 0) return t;
  }

  return _fallback->getCurrentTime();
}

void AutoDiscoverRTCClock::setCurrentTime(uint32_t time) { 
  if (ds3231_success) {
    rtc_3231.adjust(DateTime(time));
  } else if (rv3028_success) {
    auto dt = DateTime(time);
    uint8_t weekday = dt.dayOfTheWeek();   // 0 = Sunday
    rtc_rv3028.setTime(dt.year(), dt.month(), weekday, dt.day(), dt.hour(), dt.minute(), dt.second());
  } else if (rtc_8563_success) {
    rtc_8563.adjust(DateTime(time));
  } else if (rtc_8130_success) {
    MESH_DEBUG_PRINTLN("RX8130CE: Setting time");
    rtc_8130.adjust(DateTime(time));
  } else {
    _fallback->setCurrentTime(time);
  }
}
