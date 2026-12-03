#pragma once

#include <RadioLib.h>

// Full receiver reset for all SX126x-family chips (SX1262, SX1268, LLCC68, STM32WLx).
// Warm sleep powers down analog, Calibrate(0x7F) refreshes ADC/PLL/image calibration,
// then re-applies RX settings that calibration may reset.
inline void sx126xResetAGC(SX126x* radio, bool rx_boost_gain) {
  radio->sleep(true);
  radio->standby(RADIOLIB_SX126X_STANDBY_RC, true);

  uint8_t calData = RADIOLIB_SX126X_CALIBRATE_ALL;
  radio->mod->SPIwriteStream(RADIOLIB_SX126X_CMD_CALIBRATE, &calData, 1, true, false);
  radio->mod->hal->delay(5);
  uint32_t start = millis();
  while (radio->mod->hal->digitalRead(radio->mod->getGpio())) {
    if (millis() - start > 50) break;
    radio->mod->hal->yield();
  }

  // Calibrate(0x7F) defaults image calibration to 902-928MHz band.
  // Re-calibrate for the actual operating frequency.
  radio->calibrateImage(radio->freqMHz);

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
