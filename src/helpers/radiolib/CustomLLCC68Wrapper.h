#pragma once

#include "CustomLLCC68.h"
#include "RadioLibWrappers.h"
#include "SX126xReset.h"
#include "SX126xFsk.h"
#include "SX126xRxDuty.h"

class CustomLLCC68Wrapper : public RadioLibWrapper {
public:
  CustomLLCC68Wrapper(CustomLLCC68& radio, mesh::MainBoard& board) : RadioLibWrapper(radio, board) { }

  bool paramsSupported(float freq, float bw, uint8_t sf, uint8_t cr) const override {
    if (sf == 0) return sideFskParamsValid(freq, bw);   // GFSK, bw = kbps
    // LLCC68: 125, 250 or 500 kHz only; SF max depends on bw (9 at 125 kHz, 10 at 250, 11 at 500)
    uint8_t sf_max = bw < 200.0f ? 9 : bw < 400.0f ? 10 : 11;
    return freq >= 150.0f && freq <= 960.0f && isStandardLoRaBandwidth(bw) && bw >= 125.0f && sf >= 5 && sf <= sf_max;
  }

  void setParams(float freq, float bw, uint8_t sf, uint8_t cr) override {
    idle();   // the chip ends up in STANDBY (SX127x always, SX126x on image calibration): next recvRaw() restarts RX
    if (fskSetParams(freq, bw, sf, cr)) return;   // GFSK side channel (sf 0), or back from it to LoRa
    sx126xBeforeFrequency((SX126x *)_radio, freq);
    ((CustomLLCC68 *)_radio)->setFrequency(freq);
    // the chip checks SF against the bandwidth it has now: SF first when narrowing, else bandwidth first
    if (((CustomLLCC68 *)_radio)->setSpreadingFactor(sf) != RADIOLIB_ERR_NONE) {
      ((CustomLLCC68 *)_radio)->setBandwidth(bw);
      ((CustomLLCC68 *)_radio)->setSpreadingFactor(sf);
    } else {
      ((CustomLLCC68 *)_radio)->setBandwidth(bw);
    }
    ((CustomLLCC68 *)_radio)->setCodingRate(cr);
    updatePreamble(sf);
    PacketMillis pm = calcMaxPacketMillis(sf, bw, cr, preambleLengthForSF(sf));
    ((CustomLLCC68 *)_radio)->setPreambleMillis(pm.preambleMillis);
    ((CustomLLCC68 *)_radio)->setMaxPayloadMillis(pm.payloadMillis);

  }

  bool lastRxHadCRC() override {
    bool crc = true;
    ((CustomLLCC68 *)_radio)->getLoRaRxHeaderInfo(NULL, &crc);
    return crc;
  }
  bool isReceivingPacket() override { 
    return ((CustomLLCC68 *)_radio)->isReceiving();
  }
  float getCurrentRSSI() override {
    return ((CustomLLCC68 *)_radio)->getRSSI(false);
  }
  float getLastRSSI() const override { return _rxps_cached ? _rxps_rssi : ((CustomLLCC68 *)_radio)->getRSSI(); }
  float getLastSNR() const override { return (SIDE_FSK && _fsk) ? fskSnr(getLastRSSI()) : _rxps_cached ? _rxps_snr : ((CustomLLCC68 *)_radio)->getSNR(); }

#if SIDE_FSK
  bool fskSupported() const override { return true; }
  bool enterFsk(float freq, float kbps) override {
    if (!sx126xEnterFsk((SX126x *)_radio, freq, kbps)) return false;
    ((CustomLLCC68 *)_radio)->setPreambleMillis(sideFskPreambleMillis(kbps));
    ((CustomLLCC68 *)_radio)->setMaxPayloadMillis(sideFskPayloadMillis(kbps));
    return true;
  }
  bool leaveFsk() override { return sx126xLeaveFsk((SX126x *)_radio); }
  bool chipState(uint16_t& irq, uint8_t& status, uint16_t& errs) override { return sx126xChipState((SX126x *)_radio, irq, status, errs); }
#endif

  float packetScore(float snr, int packet_len) override {
    int sf = ((CustomLLCC68 *)_radio)->spreadingFactor;
    return packetScoreInt(snr, sf, packet_len);
  }
  uint8_t getSpreadingFactor() const override { return ((CustomLLCC68 *)_radio)->spreadingFactor; }

  void prepareTransmit() override {
    uint16_t errs = 0;
    if (sx126xReapplyTx((SX126x *)_radio, _tx_dbm, &errs)) {
      n_tx_repairs++;
      MESH_DEBUG_PRINTLN("SX126x: PA registers had changed, re-applied (#%u)", (unsigned)n_tx_repairs);
    }
    // XOSC_START_ERR (bit 5) is normal with a TCXO; anything else is worth showing
    if (errs & ~0x0020) _last_dev_errors = errs;
  }

  void doResetAGC() override { sx126xResetAGC((SX126x *)_radio, getRxBoostedGainMode()); }

  // rx power save (receive duty cycle, `set radio.rxps`)
#if !defined(STM32_PLATFORM)
  void checkBusyLine() override { sx126xCheckBusy((SX126x *)_radio); }
  int busyLine() const override { return sx126xBusyDead() ? 0 : 1; }
#endif
  // without BUSY an SPI access cannot tell a sleeping chip from one that listens
  bool supportsRxPowerSave() const override { return !sx126xBusyDead(); }
  bool rxDutyInputs(uint8_t& sf, float& bw_khz, uint32_t& transition_us) override {
    sf = ((CustomLLCC68 *)_radio)->spreadingFactor;
    bw_khz = ((CustomLLCC68 *)_radio)->bandwidthKhz;
    transition_us = sx126xRxDutyTransitionUs((SX126x *)_radio);
    return true;
  }
  int16_t startRxDutyCycle(uint32_t rx_us, uint32_t sleep_us) override {
    return sx126xStartRxDutyCycle((SX126x *)_radio, rx_us, sleep_us);
  }
  bool radioIsInRx() override { return sx126xIsInRx((SX126x *)_radio); }

  bool supportsRxBoostedGain() const override { return true; }
  bool setRxBoostedGainMode(bool en) override {
    return ((CustomLLCC68 *)_radio)->setRxBoostedGainMode(en) == RADIOLIB_ERR_NONE;
  }
  bool getRxBoostedGainMode() const override {
    return ((CustomLLCC68 *)_radio)->getRxBoostedGainMode();
  }
};
