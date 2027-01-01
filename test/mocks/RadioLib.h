#pragma once

// An SX126x with a clock of its own for test_sx126x_busy: a calibration keeps it busy 3.5 ms and what comes meanwhile
// is lost, as in the real one. RadioLib 7.8.1's waits for BUSY are the same as in Module::SPItransferStream().

#include <cmath>
#include <cstddef>
#include <cstdint>

#define RADIOLIB_ERR_NONE 0
#define RADIOLIB_SX126X_CMD_CALIBRATE 0x89
#define RADIOLIB_SX126X_CALIBRATE_ALL 0x7F
#define RADIOLIB_SX126X_SYNC_WORD_PRIVATE 0x12
#define RADIOLIB_SX126X_STANDBY_RC 0
#define RADIOLIB_SX126X_CAL_IMG_FREQ_TRIG_MHZ 20.0f
#define RADIOLIB_SX126X_REG_OCP_CONFIGURATION 0x08E7
#define RADIOLIB_SX126X_REG_TX_CLAMP_CONFIG 0x08D8

enum Line { LINE_GOOD, LINE_LOW, LINE_HIGH };
inline uint64_t g_us = 0;            // the clock
inline uint64_t g_busy_until = 0;    // the chip works until then
inline uint32_t g_stall_us = 0;      // an interrupt that holds the CPU right after the next command, once
inline Line g_line = LINE_GOOD;
inline int g_lost = 0;               // commands sent to a busy chip

inline uint32_t micros() { return (uint32_t)(g_us += 2); }
inline uint32_t millis() { return (uint32_t)((g_us += 2) / 1000); }

struct FakeHal {
  void delay(uint32_t ms) { g_us += ms * 1000ull; }
  void delayMicroseconds(uint32_t us) { g_us += us; }
  void yield() { g_us += 10; }
  uint32_t digitalRead(uint32_t) {
    g_us += 1;
    return g_line == LINE_HIGH || (g_line == LINE_GOOD && g_us < g_busy_until);
  }
};

struct Module {
  FakeHal fake;
  FakeHal* hal = &fake;
  uint32_t getGpio() { return 1; }
  void waitBusy() {
    uint64_t start = g_us;
    while (hal->digitalRead(1) && g_us - start < 1000000) hal->yield();
  }
  bool command(uint32_t busy_us, bool wait = true) {
    if (wait) waitBusy();
    g_us += 20;
    bool lost = g_us < g_busy_until;
    if (lost) g_lost++; else g_busy_until = g_us + busy_us;
    g_us += g_stall_us;
    g_stall_us = 0;
    if (wait) { hal->delayMicroseconds(1); waitBusy(); }
    return !lost;
  }
  int16_t SPIwriteStream(uint16_t, const uint8_t*, size_t, bool wait, bool) { command(3500, wait); return 0; }
};

struct SX126x {
  Module module;
  Module* mod = &module;
  float freqMHz = 869.618f;
  float set_freq = 0;      // what the chip has
  bool useRegulatorLDO = false;
  int16_t cmd() { mod->command(10); return 0; }
  int16_t sleep(bool) { return cmd(); }
  int16_t standby() { return cmd(); }
  int16_t standby(uint8_t, bool) { return cmd(); }
  int16_t calibrateImage(float) { mod->command(3000); return 0; }
  int16_t setFrequency(float f) {   // SX1262::setFrequency()
    if (fabsf(f - freqMHz) >= RADIOLIB_SX126X_CAL_IMG_FREQ_TRIG_MHZ) calibrateImage(f);
    freqMHz = f;
    if (mod->command(10)) set_freq = f;
    return 0;
  }
  int16_t setRegulatorLDO() { return cmd(); }
  int16_t setRegulatorDCDC() { return cmd(); }
  int16_t setSyncWord(uint8_t) { return cmd(); }
  int16_t setCRC(uint8_t) { return cmd(); }
  int16_t setCurrentLimit(float) { return cmd(); }
  int16_t setDio2AsRfSwitch(bool) { return cmd(); }
  int16_t setRxBoostedGainMode(bool) { return cmd(); }
  int16_t setOutputPower(int8_t) { return cmd(); }
  int16_t fixPaClamping(bool) { return cmd(); }
  int16_t readRegister(uint16_t, uint8_t* d, size_t n) { for (size_t i = 0; i < n; i++) d[i] = 0; return cmd(); }
  int16_t writeRegister(uint16_t, uint8_t*, size_t) { return cmd(); }
  uint16_t getDeviceErrors() { cmd(); return 0; }
  int16_t clearDeviceErrors() { return cmd(); }
};
