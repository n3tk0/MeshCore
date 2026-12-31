#pragma once

#include <RadioLib.h>

// GFSK for the LoRa OTA side channel on SX126x-family chips (SX1262, SX1268, LLCC68, STM32WLx).
//
// The radio API keeps its (freq, bw, sf, cr): sf 0 means GFSK and bw is then the bit rate in kbps (cr unused).
// So `tempradio 869.525,100,0,0,<mins>` and an OTA BEGIN with sf 0 switch to GFSK 100 kbps, and the next
// setParams() with a LoRa sf (the normal settings) goes back to LoRa. Only the packet type and its settings
// change: TCXO, regulator, PA, RF switch and RX gain stay as the chip's begin() left them.
//
// Settings (both ends must match): Gaussian BT 0.5, deviation 0.35 x bit rate (modulation index 0.7), RX
// bandwidth with room for the deviation and a 20 kHz crystal error, 64-bit preamble, sync word "MCOT",
// variable length up to 255, CRC-16 CCITT, whitening. A MeshCore packet goes in one GFSK packet as it is.
//
// 100 kbps takes ~170 kHz, so it fits the 250 kHz of 869.40-869.65 MHz centred on 869.525.

#include "SideFskConfig.h"

#define SIDE_FSK_MIN_KBPS       4.8f
#define SIDE_FSK_MAX_KBPS       250.0f   // SX126x needs deviation + bit rate / 2 <= 250 kHz: 0.85 x 250 = 212

inline float sideFskDeviationKhz(float kbps) { return kbps * 0.35f; }

// the narrowest SX126x GFSK RX bandwidth that holds the signal and the crystal error of both ends
inline float sideFskRxBwKhz(float kbps) {
  static const float BWS[] = { 4.8f, 5.8f, 7.3f, 9.7f, 11.7f, 14.6f, 19.5f, 23.4f, 29.3f, 39.0f, 46.9f, 58.6f, 78.2f,
                               93.8f, 117.3f, 156.2f, 187.2f, 234.3f, 312.0f, 373.6f, 467.0f };
  float need = kbps + 2.0f * sideFskDeviationKhz(kbps) + 20.0f;
  for (float b : BWS) if (b >= need) return b;
  return 467.0f;
}

inline bool sideFskParamsValid(float freq, float kbps) {
  return SIDE_FSK && freq >= 150.0f && freq <= 960.0f && kbps >= SIDE_FSK_MIN_KBPS - 0.01f && kbps <= SIDE_FSK_MAX_KBPS + 0.01f;
}

// After a calibration (all blocks ~3.5 ms, plus 5 ms for the TCXO to start) the chip ignores commands until BUSY goes
// low. On a board whose BUSY line does not work (it reads low all the time) every setting sent meanwhile is lost: a
// Faketec sent GFSK at the same rate whatever was set, and stayed deaf on LoRa after it. So wait it out by the clock too.
#define SX126X_CAL_SETTLE_MS    12

inline int16_t sx126xCalImageSettled(SX126x* r, float freq) {
  r->mod->hal->delay(SX126X_CAL_SETTLE_MS);
  int16_t st = r->calibrateImage(freq);
  r->mod->hal->delay(SX126X_CAL_SETTLE_MS);
  return st;
}

// How long BUSY stays high for a calibration of all blocks, in us: 0 = the line does not work. The chip must be in
// standby; the caller sets the frequency again.
inline uint32_t sx126xBusyTestUs(SX126x* r, float freq) {
  uint8_t cal = RADIOLIB_SX126X_CALIBRATE_ALL;
  r->mod->SPIwriteStream(RADIOLIB_SX126X_CMD_CALIBRATE, &cal, 1, false, false);
  r->mod->hal->delayMicroseconds(5);
  uint32_t start = micros(), us = 0;
  while (us < 50000 && r->mod->hal->digitalRead(r->mod->getGpio())) us = micros() - start;
  sx126xCalImageSettled(r, freq);
  return us;
}

// From LoRa (or GFSK at other settings) to GFSK. The chip must be in standby. False: some setting failed
// (the caller goes back to LoRa).
inline bool sx126xEnterFsk(SX126x* r, float freq, float kbps) {
#if !SIDE_FSK
  return false;
#else
  uint8_t gain = 0;
  r->readRegister(RADIOLIB_SX126X_REG_RX_GAIN, &gain, 1);   // the packet type change calibrates: keep the RX gain
  // every setter below sends all the modulation settings from RadioLib's cache, still zero when beginFSK() never
  // ran: bit rate 0 and no valid RX bandwidth code, which the chip may refuse ("failed to execute"), and GFSK was
  // then given up without a word. Valid values first, as beginFSK() does (RADIOLIB_GODMODE)
  r->bitRate = 21333;                                  // 48 kbps
  r->frequencyDev = 17616;                             // 16.8 kHz
  r->rxBandwidth = RADIOLIB_SX126X_GFSK_RX_BW_117_3;
  r->pulseShape = RADIOLIB_SX126X_GFSK_FILTER_GAUSS_0_5;
  // the same for the packet settings, sent whole from setSyncWord() on (a preamble of 0 bits is not valid either)
  r->preambleLengthFSK = SIDE_FSK_PREAMBLE_BITS;
  r->crcTypeFSK = RADIOLIB_SX126X_GFSK_CRC_2_BYTE_INV;
  r->packetType = RADIOLIB_SX126X_GFSK_PACKET_VARIABLE;
  int16_t st = r->config(RADIOLIB_SX126X_PACKET_TYPE_GFSK);
  // config() calibrates all blocks, the image for 902-928 MHz; setFrequency() alone does it again only after a
  // jump of 20 MHz
  if (st == RADIOLIB_ERR_NONE) st = sx126xCalImageSettled(r, freq);
  if (st == RADIOLIB_ERR_NONE) st = r->setFrequency(freq);
  if (st == RADIOLIB_ERR_NONE) st = r->setDataShaping(RADIOLIB_SHAPING_0_5);
  if (st == RADIOLIB_ERR_NONE) st = r->setBitRate(kbps);
  if (st == RADIOLIB_ERR_NONE) st = r->setFrequencyDeviation(sideFskDeviationKhz(kbps));
  if (st == RADIOLIB_ERR_NONE) st = r->setRxBandwidth(sideFskRxBwKhz(kbps));
  uint8_t sync[SIDE_FSK_SYNC_LEN] = { 'M', 'C', 'O', 'T' };
  if (st == RADIOLIB_ERR_NONE) st = r->setSyncWord(sync, SIDE_FSK_SYNC_LEN);
  if (st == RADIOLIB_ERR_NONE) st = r->setPreambleLength(SIDE_FSK_PREAMBLE_BITS);
  // RadioLib makes the preamble detector min(sync word, preamble) = 32 bits: a few bits lost
  // while the receiver settles and the packet is missed. 16 bits (as GDFU), sent with the packet params by the
  // setters below (RADIOLIB_GODMODE)
  r->preambleDetLength = RADIOLIB_SX126X_GFSK_PREAMBLE_DETECT_16;
  if (st == RADIOLIB_ERR_NONE) st = r->variablePacketLengthMode(RADIOLIB_SX126X_MAX_PACKET_LENGTH);
  if (st == RADIOLIB_ERR_NONE) st = r->setCRC(2, 0x1D0F, 0x1021, true);
  if (st == RADIOLIB_ERR_NONE) st = r->setWhitening(true, 0x01FF);
  if (st == RADIOLIB_ERR_NONE) st = r->fixSensitivity();   // errata 15.1: register 0x0889 for everything but LoRa 500 kHz
  r->writeRegister(RADIOLIB_SX126X_REG_RX_GAIN, &gain, 1);
  return st == RADIOLIB_ERR_NONE;
#endif
}

// Back to LoRa: the packet type and the LoRa settings the frequency/SF/BW/CR setters do not write. The caller
// then sets frequency, SF, BW, CR and preamble as for any change of LoRa settings.
inline bool sx126xLeaveFsk(SX126x* r) {
#if !SIDE_FSK
  return true;   // never entered
#else
  uint8_t gain = 0;
  r->readRegister(RADIOLIB_SX126X_REG_RX_GAIN, &gain, 1);
  int16_t st = r->config(RADIOLIB_SX126X_PACKET_TYPE_LORA);
  if (st == RADIOLIB_ERR_NONE) st = sx126xCalImageSettled(r, r->freqMHz);   // as above: else the normal channel hears worse
  if (st == RADIOLIB_ERR_NONE) st = r->setSyncWord(RADIOLIB_SX126X_SYNC_WORD_PRIVATE);
  if (st == RADIOLIB_ERR_NONE) st = r->setCRC(1);
  if (st == RADIOLIB_ERR_NONE) st = r->explicitHeader();
  r->writeRegister(RADIOLIB_SX126X_REG_RX_GAIN, &gain, 1);
  return st == RADIOLIB_ERR_NONE;
#endif
}

// The longest a GFSK packet can be on air, for the "receiving" checks of the Custom* chips (preamble: preamble +
// sync word bits, the time until SYNC_WORD_VALID can come, plus 5 ms; payload: a 255-byte packet).
inline uint32_t sideFskPreambleMillis(float kbps) {
  return sideFskPreambleMs(kbps);
}
inline uint32_t sideFskPayloadMillis(float kbps) {
  return sideFskPayloadMs(kbps);
}
