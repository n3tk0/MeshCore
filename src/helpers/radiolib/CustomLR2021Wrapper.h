#pragma once

#include "CustomLR2021.h"
#include "RadioLibWrappers.h"
#include "SX126xFsk.h"   // the GFSK side channel settings (sideFsk*), shared with the SX126x chips

#ifndef USE_LR2021
#define USE_LR2021
#endif

#ifndef LR2021_RX_BOOST_LEVEL
#define LR2021_RX_BOOST_LEVEL 7
#endif

class CustomLR2021Wrapper : public RadioLibWrapper {
public:
  CustomLR2021Wrapper(CustomLR2021& radio, mesh::MainBoard& board) : RadioLibWrapper(radio, board) { }
#if defined(USE_LR2021)
  bool chipIsLr2021() const override { return true; }
#endif

  bool paramsSupported(float freq, float bw, uint8_t sf, uint8_t cr) const override {
    if (sf == 0) return SIDE_FSK && sideFskParamsValid(freq, bw);   // GFSK, bw = kbps
    return true;   // LoRa: as before (the LR2021 takes more bandwidths than the SX126x list)
  }

  void setParams(float freq, float bw, uint8_t sf, uint8_t cr) override {
    auto r = (CustomLR2021 *)_radio;
    // LR2021 only accepts RF/modulation config commands while in STANDBY mode.
    // Re-configuring while in continuous RX gets silently rejected (-706),
    // which broke hot frequency changes over BLE.
    int16_t status = r->standby();
    if (status != RADIOLIB_ERR_NONE) { MESH_DEBUG_PRINTLN("CustomLR2021Wrapper: standby() -> %d", status); }
    if (fskSetParams(freq, bw, sf, cr)) {   // GFSK side channel (sf 0), or a refused GFSK put back to LoRa
      RadioLibWrapper::idle();   // the next recvRaw() starts receiving
      return;
    }
    if ((status = r->setFrequency(freq)) != RADIOLIB_ERR_NONE) { MESH_DEBUG_PRINTLN("CustomLR2021Wrapper: setFrequency() -> %d", status); }
    if ((status = r->setSpreadingFactor(sf)) != RADIOLIB_ERR_NONE) { MESH_DEBUG_PRINTLN("CustomLR2021Wrapper: setSpreadingFactor() -> %d", status); }
    if ((status = r->setBandwidth(bw)) != RADIOLIB_ERR_NONE) { MESH_DEBUG_PRINTLN("CustomLR2021Wrapper: setBandwidth() -> %d", status); }
    if ((status = r->setCodingRate(cr)) != RADIOLIB_ERR_NONE) { MESH_DEBUG_PRINTLN("CustomLR2021Wrapper: setCodingRate() -> %d", status); }
    updatePreamble(sf);
    // internal idle() sets STATE_IDLE, which triggers a startReceive() on the next loop
    status = applySideDetectorConfig();
    if (status != RADIOLIB_ERR_NONE) { MESH_DEBUG_PRINTLN("CustomLR2021Wrapper: applySideDetectorConfig() -> %d", status); }
    PacketMillis pm = calcMaxPacketMillis(sf, bw, cr, preambleLengthForSF(sf));
    r->setPreambleMillis(pm.preambleMillis);      // pure in-memory setters, no standby needed
    r->setMaxPayloadMillis(pm.payloadMillis);

  }

  bool configSideDetectors(const uint8_t* sideDetSFs, uint8_t num, float bw) override {
    LR2021LoRaSideDetector_t tmp[3];
    uint8_t sf = getSpreadingFactor();

    if (sf >= 10 && num > 1) { return false; }  // only 1 side detector allowed when primary SF >= 10
    for (int i = 0; i < num; i++) {
      if (sideDetSFs[i] > 12 || sideDetSFs[i] < 5) { return false; }  // must be valid SF
      if (sideDetSFs[i] <= sf) { return false; }  // must be < primary SF
      if (sideDetSFs[i] > sf + 4) { return false; }  // span must not be > 4

      tmp[i].sf = sideDetSFs[i];
      float tSym = calcTsym(tmp[i].sf, bw);
      if (tSym >= 16.0f) {
        tmp[i].ldro = true;
      } else {
        tmp[i].ldro = false; 
      }
      tmp[i].invertIQ = false;
      tmp[i].syncWord = 0x12;
    }
    int16_t status = ((CustomLR2021 *)_radio)->setSideDetector(tmp, num);
    RadioLibWrapper::idle(); // trigger startReceive()
    MESH_DEBUG_PRINTLN("setSideDetector() returned %d", status);

    if (status == RADIOLIB_ERR_NONE) {
      for (int i = 0; i < num; i++) { _sideDet[i] = tmp[i]; }
      _numSideDet = num;
    } else {
      return false;
    }
    
    return true;
  }

  int16_t applySideDetectorConfig() {
    int16_t status = ((CustomLR2021 *)_radio)->setSideDetector(_sideDet, _numSideDet);
    RadioLibWrapper::idle(); // trigger startReceive()
    return status;
  }

  float calcTsym(uint8_t sf, float bw) {
    float tSym = (float)(uint32_t(1) << sf) / (float)bw;
    return tSym;
  }

  bool lastRxHadCRC() override {
    bool crc = true;
    ((CustomLR2021 *)_radio)->getLoRaRxHeaderInfo(NULL, &crc);
    return crc;
  }
  bool isReceivingPacket() override {
    return ((CustomLR2021 *)_radio)->isReceiving();
  }

  float getCurrentRSSI() override {
    float rssi = -110;
    ((CustomLR2021 *)_radio)->getRssiInst(&rssi);
    return rssi;
  }

  void onSendFinished() override {
    RadioLibWrapper::onSendFinished();
    if (!_fsk) _radio->setPreambleLength(preambleLengthForSF(getSpreadingFactor())); // overcomes weird issues with small and big pkts (LoRa only)
  }

  float getLastRSSI() const override { return _rxps_cached ? _rxps_rssi : ((CustomLR2021 *)_radio)->getRSSI(); }
  float getLastSNR() const override {
    return (SIDE_FSK && _fsk) ? fskSnr(getLastRSSI()) : _rxps_cached ? _rxps_snr : ((CustomLR2021 *)_radio)->getSNR();
  }

#if SIDE_FSK
  // GFSK side channel for LoRa OTA, the same settings as SX126xFsk.h so an LR2021 companion and an SX1262
  // repeater understand each other (not tried on air yet; the app falls back to LoRa when GFSK gets lost)
  bool fskSupported() const override { return true; }
  bool enterFsk(float freq, float kbps) override {
    static const uint8_t sync[SIDE_FSK_SYNC_LEN] = { 'M', 'C', 'O', 'T' };
    auto r = (CustomLR2021 *)_radio;
    if (!r->enterFsk(freq, kbps, lr2021FskRxBwKhz(kbps), sideFskDeviationKhz(kbps), sync, SIDE_FSK_SYNC_LEN,
                     SIDE_FSK_PREAMBLE_BITS)) return false;
    r->setPreambleMillis(sideFskPreambleMillis(kbps));
    r->setMaxPayloadMillis(sideFskPayloadMillis(kbps));
    return true;
  }
  bool leaveFsk() override { return ((CustomLR2021 *)_radio)->leaveFsk(); }

  // the narrowest LR2021 GFSK RX bandwidth that holds the signal and the crystal error of both ends (its list
  // differs from the SX126x one, and RadioLib rounds to the nearest, which can be narrower)
  static float lr2021FskRxBwKhz(float kbps) {
    static const float BWS[] = { 4.8f, 5.8f, 7.4f, 9.7f, 12.0f, 14.9f, 19.2f, 23.1f, 29.8f, 38.5f, 46.3f, 59.5f, 76.9f,
                                 92.6f, 119.0f, 153.8f, 185.2f, 238.1f, 307.7f, 370.4f, 476.2f };
    float need = kbps + 2.0f * sideFskDeviationKhz(kbps) + 20.0f;
    for (float b : BWS) if (b >= need) return b + 0.1f;   // a hair above, so RadioLib's rounding keeps this one
    return 476.2f;
  }
#endif

  // rx power save (receive duty cycle, `set radio.rxps`): the same timing as the SX126x (RxDutyCycle.h)
  bool supportsRxPowerSave() const override { return true; }
  bool rxDutyInputs(uint8_t& sf, float& bw_khz, uint32_t& transition_us) override {
    auto r = (CustomLR2021 *)_radio;
    sf = r->getSpreadingFactor();
    bw_khz = r->getBandwidthKhz();
    transition_us = r->rxDutyTransitionUs();
    return true;
  }
  int16_t startRxDutyCycle(uint32_t rx_us, uint32_t sleep_us) override {
    return ((CustomLR2021 *)_radio)->startRxDutyCycle(rx_us, sleep_us);
  }
  bool radioIsInRx() override { return ((CustomLR2021 *)_radio)->isInRx(); }

  uint8_t getSpreadingFactor() const override { return ((CustomLR2021 *)_radio)->getSpreadingFactor(); }
  // power off: sleep without retention (cold, the lowest current); the next start resets the chip anyway
  void powerOff() override { ((CustomLR2021 *)_radio)->sleep(false, 0); }
  
  bool supportsRxBoostedGain() const override { return true; }
  bool setRxBoostedGainMode(bool en) override {
    ((CustomLR2021 *)_radio)->standby(); // LR2021 must be in standby to accept setRxBoostedGainMode
    int16_t status = ((CustomLR2021 *)_radio)->setRxBoostedGainMode(en ? LR2021_RX_BOOST_LEVEL: 0);
    RadioLibWrapper::idle(); // trigger startReceive()
    return status == RADIOLIB_ERR_NONE;
  }

  bool getRxBoostedGainMode() const override {
    return ((CustomLR2021 *)_radio)->getRxBoostedGainMode();
  }

  protected:
    LR2021LoRaSideDetector_t _sideDet[3];
    size_t _numSideDet = 0;

};
