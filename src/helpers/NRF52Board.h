#pragma once

#include <Arduino.h>
#include <MeshCore.h>
#include <helpers/KeyValueStore.h>

#if defined(NRF52_PLATFORM)

#include <nrf_gpio.h>

// SYSTEMOFF wakes at once when a SENSE_LOW pin is already low (the finger still on the power-off
// button): wait for it to be let go, 5 s at most, before arming the wake. nrf_pin as for nrf_gpio_*.
static inline void nrf52WaitPinReleased(uint32_t nrf_pin, nrf_gpio_pin_pull_t pull) {
  nrf_gpio_cfg_input(nrf_pin, pull);
  delay(2);
  uint32_t start = millis();
  while (nrf_gpio_pin_read(nrf_pin) == 0 && millis() - start < 5000) delay(10);
  delay(30);   // contact bounce
}

#ifdef NRF52_POWER_MANAGEMENT
// Shutdown Reason Codes (stored in GPREGRET before SYSTEMOFF)
#define SHUTDOWN_REASON_NONE          0x00
#define SHUTDOWN_REASON_LOW_VOLTAGE   0x4C  // 'L' - Runtime low voltage threshold
#define SHUTDOWN_REASON_USER          0x55  // 'U' - User requested powerOff()
#define SHUTDOWN_REASON_BOOT_PROTECT  0x42  // 'B' - Boot voltage protection

// Boards provide this struct with their hardware-specific settings and callbacks.
struct PowerMgtConfig {
  // LPCOMP wake configuration (for voltage recovery from SYSTEMOFF)
  uint8_t lpcomp_ain_channel;       // AIN0-7 for voltage sensing pin
  uint8_t lpcomp_refsel;            // REFSEL value: 0-6=1/8..7/8, 7=ARef, 8-15=1/16..15/16

  // Boot protection voltage threshold (millivolts)
  // Set to 0 to disable boot protection
  uint16_t voltage_bootlock;
};
#endif

class NRF52Board : public mesh::MainBoard {
private:
  bool pwrmgt_initialised = false;

protected:
  uint8_t startup_reason;
  char *ota_name;

#ifdef NRF52_POWER_MANAGEMENT
  void pwrmgtInit();
  uint32_t reset_reason;              // RESETREAS register value
  uint8_t shutdown_reason;            // GPREGRET value (why we entered last SYSTEMOFF)
  uint16_t boot_voltage_mv;           // Battery voltage at boot (millivolts)

  bool checkBootVoltage(const PowerMgtConfig* config);
  void enterSystemOff(uint8_t reason);
  void configureVoltageWake(uint8_t ain_channel, uint8_t refsel);
  void pwrmgtWakeArmVbus();
  virtual void initiateShutdown(uint8_t reason);
#endif

public:
  NRF52Board(char *otaname) : ota_name(otaname) {}
  const char* otaName() const { return ota_name; }   // the Bluetooth name after `start ota`
  virtual void begin();
  virtual uint8_t getStartupReason() const override { return startup_reason; }
  virtual float getMCUTemperature() override;
  virtual void reboot() override;   // a reset we mean to do: not counted as a crash (BootGuard.h)
  virtual void shutdownPeripherals();
  virtual void powerOff() override;
  virtual bool getBootloaderVersion(char* version, size_t max_len) override;
  virtual bool startOTAUpdate(const char *id, char reply[]) override;
  bool rebootToBootloader(bool usb) override;
  bool usbHostConnected() override;
  virtual void sleep(uint32_t secs) override;
  bool isExternalPowered() override;

  void attachDynamicPrefs(KeyValueStore* prefs) { }  // no-op

#ifndef NRF52_POWER_MANAGEMENT
  // RESETREAS as the core's init() read it (and cleared it): 0 = power-on. Without this every nRF52 board
  // said 0, so our UI took each reset (reboot, DFU update, watchdog) for a new battery and asked about the
  // antenna again, with TX off until answered (the app then got 'companion error 4' on every send).
  virtual uint32_t getResetReason() const override { return readResetReason(); }
#endif
  const char* getResetReasonString(uint32_t reason) override;

#ifdef NRF52_POWER_MANAGEMENT
  uint16_t getBootVoltage() override { return boot_voltage_mv; }
  virtual uint32_t getResetReason() const override { return reset_reason; }
  uint8_t getShutdownReason() const override { return shutdown_reason; }
  const char* getShutdownReasonString(uint8_t reason) override;
  bool isPwrMgtInitialised() const override { return pwrmgt_initialised; }
  #ifdef PWRMGT_LPCOMP_AIN
    bool getWakeLpcompSupported() const override { return true; }
  #endif
#endif
};

/*
 * The NRF52 has an internal DC/DC regulator that allows increased efficiency
 * compared to the LDO regulator. For being able to use it, the module/board
 * needs to have the required inductors and capacitors populated. If the
 * hardware requirements are met, this subclass can be used to enable the DC/DC
 * regulator.
 */
class NRF52BoardDCDC : virtual public NRF52Board {
public:
  NRF52BoardDCDC() {}
  virtual void begin() override;
};
#endif