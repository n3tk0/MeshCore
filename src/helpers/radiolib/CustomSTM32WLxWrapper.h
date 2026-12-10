#pragma once

#include "CustomSTM32WLx.h"
#include "RadioLibWrappers.h"
#include "SX126xReset.h"
#include "SX126xFsk.h"
#include <math.h>

class CustomSTM32WLxWrapper : public RadioLibWrapper {
public:
  CustomSTM32WLxWrapper(CustomSTM32WLx& radio, mesh::MainBoard& board) : RadioLibWrapper(radio, board) { }

  bool paramsSupported(float freq, float bw, uint8_t sf, uint8_t cr) const override {
    if (sf == 0) return sideFskParamsValid(freq, bw);   // GFSK, bw = kbps
    return freq >= 150.0f && freq <= 960.0f && isStandardLoRaBandwidth(bw) && sf >= 5 && sf <= 12;
  }

  void setParams(float freq, float bw, uint8_t sf, uint8_t cr) override {
    idle();   // the chip ends up in STANDBY (SX127x always, SX126x on image calibration): next recvRaw() restarts RX
    if (fskSetParams(freq, bw, sf, cr)) return;   // GFSK side channel (sf 0), or back from it to LoRa
    ((CustomSTM32WLx *)_radio)->setFrequency(freq);
    ((CustomSTM32WLx *)_radio)->setSpreadingFactor(sf);
    ((CustomSTM32WLx *)_radio)->setBandwidth(bw);
    ((CustomSTM32WLx *)_radio)->setCodingRate(cr);
    updatePreamble(sf);
    PacketMillis pm = calcMaxPacketMillis(sf, bw, cr, preambleLengthForSF(sf));
    ((CustomSTM32WLx *)_radio)->setPreambleMillis(pm.preambleMillis);
    ((CustomSTM32WLx *)_radio)->setMaxPayloadMillis(pm.payloadMillis);
  }

  bool lastRxHadCRC() override {
    bool crc = true;
    ((CustomSTM32WLx *)_radio)->getLoRaRxHeaderInfo(NULL, &crc);
    return crc;
  }
  bool isReceivingPacket() override { 
    return ((CustomSTM32WLx *)_radio)->isReceiving();
  }
  float getCurrentRSSI() override {
    return ((CustomSTM32WLx *)_radio)->getRSSI(false);
  }
  float getLastRSSI() const override { return ((CustomSTM32WLx *)_radio)->getRSSI(); }
  float getLastSNR() const override { return (SIDE_FSK && _fsk) ? fskSnr(getLastRSSI()) : ((CustomSTM32WLx *)_radio)->getSNR(); }

#if SIDE_FSK
  bool fskSupported() const override { return true; }
  bool enterFsk(float freq, float kbps) override {
    if (!sx126xEnterFsk((SX126x *)_radio, freq, kbps)) return false;
    ((CustomSTM32WLx *)_radio)->setPreambleMillis(sideFskPreambleMillis(kbps));
    ((CustomSTM32WLx *)_radio)->setMaxPayloadMillis(sideFskPayloadMillis(kbps));
    return true;
  }
  bool leaveFsk() override { return sx126xLeaveFsk((SX126x *)_radio); }
#endif

  float packetScore(float snr, int packet_len) override {
    int sf = ((CustomSTM32WLx *)_radio)->spreadingFactor;
    return packetScoreInt(snr, sf, packet_len);
  }
  uint8_t getSpreadingFactor() const override { return ((CustomSTM32WLx *)_radio)->spreadingFactor; }

  void doResetAGC() override { sx126xResetAGC((SX126x *)_radio, getRxBoostedGainMode()); }
};
