#pragma once

#include <RadioLib.h>

// The BUSY line. A chip that calibrates (all blocks ~3.5 ms, plus 5 ms for a TCXO to start) ignores commands until
// BUSY goes low, and RadioLib waits for that. With a bad joint the line reads low all the time and everything sent
// meanwhile is lost: a Faketec sent GFSK at one and the same rate and stayed deaf on LoRa after it (2026-12-31). So the
// line is checked at the start and at each AGC reset, and while it does not work the slow steps are waited out by the clock.
#define SX126X_CAL_SETTLE_MS    12

#if defined(STM32_PLATFORM)   // the radio is in the same chip: no line to break (and these boards have no flash to spare)
inline bool sx126xBusyDead() { return false; }
inline void sx126xSetBusyDead(bool) { }
#else
inline bool& sx126xBusyDeadRef() { static bool dead = false; return dead; }
inline bool sx126xBusyDead() { return sx126xBusyDeadRef(); }
inline void sx126xSetBusyDead(bool dead) { sx126xBusyDeadRef() = dead; }
#endif

inline void sx126xSettle(SX126x* r, uint32_t ms) { if (sx126xBusyDead()) r->mod->hal->delay(ms); }

// RadioLib's setFrequency() calibrates the image after a jump of 20 MHz and sends the frequency at once: without BUSY
// that is lost. Call it before setFrequency(), which then finds the calibration done.
inline void sx126xBeforeFrequency(SX126x* r, float freq) {
  if (!sx126xBusyDead() || fabsf(freq - r->freqMHz) < RADIOLIB_SX126X_CAL_IMG_FREQ_TRIG_MHZ) return;
  if (r->calibrateImage(freq) == RADIOLIB_ERR_NONE) r->freqMHz = freq;
  sx126xSettle(r, SX126X_CAL_SETTLE_MS);
}

#if !defined(STM32_PLATFORM)
// How long BUSY stays high for a calibration of all blocks, in us: 0 = the line does not work. The chip must be in
// standby; its image calibration is then for 902-928 MHz, the caller does it again.
inline uint32_t sx126xBusyUs(SX126x* r) {
  uint8_t cal = RADIOLIB_SX126X_CALIBRATE_ALL;
  for (int i = 0; i < 2; i++) {   // an interrupt longer than the calibration would hide it: a dead line is so twice
    // not waiting for BUSY after the command (4th argument): RadioLib would return with the line low again
    r->mod->SPIwriteStream(RADIOLIB_SX126X_CMD_CALIBRATE, &cal, 1, false, false);
    r->mod->hal->delayMicroseconds(5);
    uint32_t start = micros(), us = 0;
    while (us < 50000 && r->mod->hal->digitalRead(r->mod->getGpio())) us = micros() - start;
    if (us >= 50000) return 0;   // always high: does not work either
    if (us >= 100) return us;    // a calibration takes ms: less was no BUSY
    r->mod->hal->delay(SX126X_CAL_SETTLE_MS);
  }
  return 0;
}

// At the start, after std_init(): checks the line, and when it does not work sends again what begin() sent while the
// chip was still calibrating (frequency, SF, BW, CR, preamble and power follow from the settings anyway).
inline void sx126xCheckBusy(SX126x* r) {
  r->standby();
  sx126xSetBusyDead(sx126xBusyUs(r) == 0);
  r->calibrateImage(r->freqMHz);
  if (!sx126xBusyDead()) return;
  sx126xSettle(r, SX126X_CAL_SETTLE_MS);
  if (r->useRegulatorLDO) r->setRegulatorLDO(); else r->setRegulatorDCDC();
  r->setSyncWord(RADIOLIB_SX126X_SYNC_WORD_PRIVATE);
  r->setCRC(1);
#ifdef SX126X_CURRENT_LIMIT
  r->setCurrentLimit(SX126X_CURRENT_LIMIT);
#endif
#ifdef SX126X_DIO2_AS_RF_SWITCH
  r->setDio2AsRfSwitch(SX126X_DIO2_AS_RF_SWITCH);
#endif
#ifdef SX126X_RX_BOOSTED_GAIN
  r->setRxBoostedGainMode(SX126X_RX_BOOSTED_GAIN);
#endif
#ifdef SX126X_REGISTER_PATCH
  uint8_t r_data = 0;
  r->readRegister(0x8B5, &r_data, 1);
  r_data |= 0x01;
  r->writeRegister(0x8B5, &r_data, 1);
#endif
}
#endif

// Full receiver reset for all SX126x-family chips (SX1262, SX1268, LLCC68, STM32WLx).
// Warm sleep powers down analog, Calibrate(0x7F) refreshes ADC/PLL/image calibration,
// then re-applies RX settings that calibration may reset.
inline void sx126xResetAGC(SX126x* radio, bool rx_boost_gain) {
  radio->sleep(true);
  sx126xSettle(radio, 2);
  radio->standby(RADIOLIB_SX126X_STANDBY_RC, true);
  sx126xSettle(radio, 2);

#if !defined(STM32_PLATFORM)
  radio->mod->hal->delay(1);   // awake also when the line stopped working since the last time
  sx126xSetBusyDead(sx126xBusyUs(radio) == 0);   // calibrates
#else
  uint8_t calData = RADIOLIB_SX126X_CALIBRATE_ALL;
  radio->mod->SPIwriteStream(RADIOLIB_SX126X_CMD_CALIBRATE, &calData, 1, true, false);
#endif
  radio->mod->hal->delay(5);
  uint32_t start = millis();
  while (radio->mod->hal->digitalRead(radio->mod->getGpio())) {
    if (millis() - start > 50) break;
    radio->mod->hal->yield();
  }

  // Calibrate(0x7F) defaults image calibration to 902-928MHz band.
  // Re-calibrate for the actual operating frequency.
  radio->calibrateImage(radio->freqMHz);
  sx126xSettle(radio, SX126X_CAL_SETTLE_MS);

#ifdef SX126X_DIO2_AS_RF_SWITCH
  radio->setDio2AsRfSwitch(SX126X_DIO2_AS_RF_SWITCH);
#endif
  // always reapply: the gain may have been changed at runtime even when no build default is set
  radio->setRxBoostedGainMode(rx_boost_gain);
#ifdef SX126X_REGISTER_PATCH
  uint8_t r_data = 0;
  radio->readRegister(0x8B5, &r_data, 1);
  r_data |= 0x01;
  radio->writeRegister(0x8B5, &r_data, 1);
#endif
}

// Puts back everything the PA needs for full output: PA config + power, over-current limit, PA
// clamping fix (datasheet 15.2) and DIO2 RF switch. A device that sent with low power after long
// uptime was fixed by a restart, so one of these gets lost in the chip; the wrappers call this before
// each transmit (in standby, well under 1 ms). dbm INT8_MAX = power not set yet (left alone).
// Returns true when the OCP or clamp register had changed; dev_errors gets GetDeviceErrors().
inline bool sx126xReapplyTx(SX126x* radio, int8_t dbm, uint16_t* dev_errors) {
  radio->standby();   // PA commands are only accepted in standby
  uint8_t ocp = 0, clamp = 0;
  radio->readRegister(RADIOLIB_SX126X_REG_OCP_CONFIGURATION, &ocp, 1);
  radio->readRegister(RADIOLIB_SX126X_REG_TX_CLAMP_CONFIG, &clamp, 1);
  bool changed = (clamp & 0x1E) != 0x1E;
#ifdef SX126X_CURRENT_LIMIT
  changed |= ocp != (uint8_t)(SX126X_CURRENT_LIMIT / 2.5f);
#endif   // without it RadioLib's begin() value stays: setOutputPower() keeps the OCP register
  uint16_t errs = radio->getDeviceErrors();
  if (errs) radio->clearDeviceErrors();
  if (dev_errors) *dev_errors = errs;

  if (dbm != INT8_MAX) radio->setOutputPower(dbm);
#ifdef SX126X_CURRENT_LIMIT
  radio->setCurrentLimit(SX126X_CURRENT_LIMIT);
#endif
  if ((clamp & 0x1E) != 0x1E) radio->fixPaClamping(true);
#ifdef SX126X_DIO2_AS_RF_SWITCH
  radio->setDio2AsRfSwitch(SX126X_DIO2_AS_RF_SWITCH);
#endif
  return changed;
}
