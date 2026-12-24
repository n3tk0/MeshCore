#pragma once

#include <RadioLib.h>
#include "MeshCore.h"

class CustomLR2021 : public LR2021 {
  uint32_t _preambleMillis = 66;
  uint32_t _maxPayloadMillis = 3934;
  uint32_t _activityAt = 0;
  bool _headerSeen = false;
  bool _gfsk = false;   // GFSK side channel packets (enterFsk) instead of LoRa
  // last applied gain level per RX path, mirroring RadioLib's gainModeLf/gainModeHf defaults
  uint8_t _rx_gain_lf = RADIOLIB_LR2021_RX_BOOST_LF;
  uint8_t _rx_gain_hf = RADIOLIB_LR2021_RX_BOOST_HF;

  public:
    CustomLR2021(Module *mod) : LR2021(mod) { irqDioNum = LR2021_IRQ_DIO; }

    bool std_init(SPIClass* spi = NULL)
    {
      
  #ifdef LR2021_TCXO_VOLTAGE
      float tcxo = LR2021_TCXO_VOLTAGE;
  #else
      float tcxo = 1.6f;
  #endif

  #ifdef LORA_CR
      uint8_t cr = LORA_CR;
  #else
      uint8_t cr = 5;
  #endif

  #if defined(P_LORA_SCLK)
    #ifdef NRF52_PLATFORM
      if (spi) { spi->setPins(P_LORA_MISO, P_LORA_SCLK, P_LORA_MOSI); spi->begin(); }
    #elif defined(RP2040_PLATFORM)
      if (spi) {
        spi->setMISO(P_LORA_MISO);
        //spi->setCS(P_LORA_NSS); // Setting CS results in freeze
        spi->setSCK(P_LORA_SCLK);
        spi->setMOSI(P_LORA_MOSI);
        spi->begin();
      }
    #else
      if (spi) spi->begin(P_LORA_SCLK, P_LORA_MISO, P_LORA_MOSI);
    #endif
  #endif
      int status = begin(LORA_FREQ, LORA_BW, LORA_SF, cr, RADIOLIB_LR2021_LORA_SYNC_WORD_PRIVATE, LORA_TX_POWER, 16, tcxo);
  #ifdef LR2021_TCXO_REQUIRED
      // the module has a TCXO: never fall back to running without it
      if (status == RADIOLIB_ERR_SPI_CMD_FAILED || status == RADIOLIB_ERR_SPI_CMD_INVALID) {
        Serial.print("ERROR: LR2021 TCXO init failed: ");
        Serial.println(status);
        return false;
      }
  #else
      // if radio init fails with -707/-706, try again with tcxo voltage set to 0.0f
      if (status == RADIOLIB_ERR_SPI_CMD_FAILED || status == RADIOLIB_ERR_SPI_CMD_INVALID) {
        tcxo = 0.0f;
        status = begin(LORA_FREQ, LORA_BW, LORA_SF, cr, RADIOLIB_LR2021_LORA_SYNC_WORD_PRIVATE, LORA_TX_POWER, 16, tcxo);
      }
  #endif
      if (status != RADIOLIB_ERR_NONE) {
        Serial.print("ERROR: radio init failed: ");
        Serial.println(status);
        return false;  // fail
      }
    
      setCRC(2);
      explicitHeader();

      
    #ifdef LR2021_RX_BOOSTED_GAIN
      setRxBoostedGainMode(LR2021_RX_BOOSTED_GAIN);
    #endif

      return true;  // success
    }
    
    float getFreqMHz() const { return freqMHz; }

    bool isHighFreqPath() const { return freqMHz > RADIOLIB_LR2021_LF_CUTOFF_FREQ; }

    int16_t setRxBoostedGainMode(uint8_t level) {
      uint8_t& applied = isHighFreqPath() ? _rx_gain_hf : _rx_gain_lf;
      int16_t status = LR2021::setRxBoostedGainMode(level);
      if (status == RADIOLIB_ERR_NONE) {
        applied = level;
      } else {
        // RadioLib caches the level before sending it; restore it so the next startReceive keeps the old gain
        LR2021::setRxBoostedGainMode(applied);
      }
      return status;
    }

    bool getRxBoostedGainMode() const { return (isHighFreqPath() ? _rx_gain_hf : _rx_gain_lf) != 0; }

    int16_t startReceive() override {
      // forget the previous packet, so a back-to-back packet doesn't inherit its timestamp (upstream PR #3956)
      _activityAt = 0; _headerSeen = false;
      // RX commands are refused (-706) unless the chip is in standby, e.g. from duty-cycled receive (rx power save)
      standby();
      // include the PREAMBLE_DETECTED irq bit in reported flags
      return LR2021::startReceive(RADIOLIB_LR2021_RX_TIMEOUT_INF, RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED), RADIOLIB_IRQ_RX_DEFAULT_MASK, 0);
    }

    bool isReceiving() {
      uint32_t irq = getIrqStatus();
      bool preamble = irq & RADIOLIB_LR2021_IRQ_PREAMBLE_DETECTED;  // bit 5
      bool header   = irq & RADIOLIB_LR2021_IRQ_LORA_HEADER_VALID;  // bit 6 (GFSK: sync word valid)
      uint32_t now  = millis();
      // upstream PR #3512: no early return on a header CRC error or a cleared header flag (a reset here
      // could drop the next packet's preamble); the state is only forgotten and the checks below go on
      if (!header && _headerSeen) {
        // something cleared the header flag, reset our state.
        _activityAt = 0; _headerSeen = false;
      }

      if (header) {
        if (!_headerSeen) { _headerSeen = true; _activityAt = now; };
        if (now - _activityAt > _maxPayloadMillis) {
          MESH_DEBUG_PRINTLN("Clearing header IRQ after %ums", _maxPayloadMillis);
          clearIrqFlags(RADIOLIB_LR2021_IRQ_PREAMBLE_DETECTED | RADIOLIB_LR2021_IRQ_LORA_HEADER_VALID | RADIOLIB_LR2021_IRQ_LORA_HDR_CRC_ERROR);
          _activityAt = 0; _headerSeen = false;
          return false;
        }
        return true;
      }
      if (preamble) {
        if (_activityAt == 0) _activityAt = now;
        if (now - _activityAt > _preambleMillis) {
          clearIrqFlags(RADIOLIB_LR2021_IRQ_PREAMBLE_DETECTED);
          _activityAt = 0;
          MESH_DEBUG_PRINTLN("Clearing preamble IRQ after %ums", _preambleMillis);
          return false;
        }
        return true;
      }
      _activityAt = 0; _headerSeen = false;
      return false;
    }
    
    int16_t readData(uint8_t* data, size_t len) override {
      // a new packet starts from scratch (upstream PR #3956: MarkRose's variant, since recvRaw() keeps the chip
      // in RX without calling startReceive() between packets)
      _activityAt = 0; _headerSeen = false;
      // upstream PR #3512: the FIFO can hold fewer bytes than the packet length (a ghost RX_DONE with an
      // empty FIFO, a late read with the next packet half written, leftovers of a cleared FIFO): reject those
      uint16_t fifoLevel = 0;
      getRxFifoLevel(&fifoLevel);
      int16_t state = LR2021::readData(data, len);
      RADIOLIB_ASSERT(state);
      // LoRa: exactly the packet; GFSK (not measured on a chip yet): at least the packet, in case the FIFO
      // level also counts the CRC or length bytes
      if (_gfsk ? (fifoLevel < len) : (fifoLevel != len)) { return RADIOLIB_ERR_PACKET_TOO_SHORT; }
      return state;
    }

    // chip mode from the status word (bits 2:0: 0 sleep, 1 standby RC, 2 standby XOSC, 3 FS, 4 RX, 5 TX)
    bool isInRx() {
      uint8_t stat1 = 0, stat2 = 0;
      if (getStatus(&stat1, &stat2, NULL) != RADIOLIB_ERR_NONE) return true;   // unknown: leave it as it is
      return (stat2 & 0x07) == 0x04;
    }

    // receive duty cycle (rx power save): same IRQ flags as startReceive(). The chip must be in standby to take
    // the command (as for every RX/config command on the LR2021).
    int16_t startRxDutyCycle(uint32_t rx_us, uint32_t sleep_us) {
      _activityAt = 0; _headerSeen = false;
      standby();
      mod->setRfSwitchState(Module::MODE_RX);
      return LR2021::startReceiveDutyCycle(rx_us, sleep_us,
          RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED), RADIOLIB_IRQ_RX_DEFAULT_MASK);
    }
    // sleep -> listen overhead RadioLib subtracts from the programmed sleep (LR2021::startReceiveDutyCycle)
    uint32_t rxDutyTransitionUs() const { return tcxoDelay + 1000; }
    float getBandwidthKhz() const { return bandwidthKhz; }

    // GFSK for the LoRa OTA side channel (SX126xFsk.h has the settings; both ends must match). RadioLib's own
    // way to GFSK (setModem/beginGFSK) resets the chip, so only the packet type is changed here (LR2021 command
    // SetPacketType, as RadioLib's private setPacketType, without its resetDCDCworkaround()). RadioLib's GFSK and
    // LoRa modulation setters apply its DC-DC switcher workaround themselves; the regulator stays as begin() left
    // it. False: some setting failed (the caller goes back to LoRa).
    bool enterFsk(float freq, float kbps, float rxBwKhz, float devKhz, const uint8_t* sync, size_t syncLen,
                  uint16_t preambleBits) {
      // every GFSK setter below sends all modulation params from RadioLib's cache, which is still all zero
      // (bit rate 0, no valid RX bandwidth code) when beginGFSK() never ran: fill it with valid values first
      bitRate = (uint32_t)(kbps * 1000.0f);
      frequencyDev = (uint32_t)(devKhz * 1000.0f);
      pulseShape = RADIOLIB_LR2021_GFSK_BPSK_FLRC_OOK_SHAPING_GAUSS_BT_0_5;
      rxBandwidth = RADIOLIB_LR2021_GFSK_OOK_RX_BW_153_8;
      uint8_t type = RADIOLIB_LR2021_PACKET_TYPE_GFSK;
      int16_t st = SPIcommand(RADIOLIB_LR2021_CMD_SET_PACKET_TYPE, true, &type, 1);
      _gfsk = true;
      if (st == RADIOLIB_ERR_NONE) st = setFrequency(freq);
      if (st == RADIOLIB_ERR_NONE) st = setDataShaping(RADIOLIB_SHAPING_0_5);
      if (st == RADIOLIB_ERR_NONE) st = setRxBandwidth(rxBwKhz);
      if (st == RADIOLIB_ERR_NONE) st = setFrequencyDeviation(devKhz);
      if (st == RADIOLIB_ERR_NONE) st = setBitRate(kbps);
      if (st == RADIOLIB_ERR_NONE) st = setSyncWord(const_cast<uint8_t*>(sync), syncLen);   // MSB first, as SX126x
      if (st == RADIOLIB_ERR_NONE) st = setPreambleLength(preambleBits);
      // RadioLib makes the preamble detector as long as the whole preamble (32 bits): one bit lost while the
      // receiver settles and the packet is missed. 16 bits, sent with the packet params by the setters below.
      preambleDetLength = 16;
      if (st == RADIOLIB_ERR_NONE) st = variablePacketLengthMode(255);
      if (st == RADIOLIB_ERR_NONE) st = setCRC(2, 0x1D0F, 0x1021, true);
      if (st == RADIOLIB_ERR_NONE) st = setWhitening(true, 0x01FF);   // SX126x/LR11xx whitening
      if (st == RADIOLIB_ERR_NONE) setRxBoostedGainMode(isHighFreqPath() ? _rx_gain_hf : _rx_gain_lf);   // keep the RX gain
      MESH_DEBUG_PRINTLN("CustomLR2021: GFSK -> %d", st);
      return st == RADIOLIB_ERR_NONE;
    }
    // back to LoRa packets: the caller then sets frequency, SF, BW, CR, preamble and side detectors as for any
    // change of LoRa settings
    bool leaveFsk() {
      uint8_t type = RADIOLIB_LR2021_PACKET_TYPE_LORA;
      int16_t st = SPIcommand(RADIOLIB_LR2021_CMD_SET_PACKET_TYPE, true, &type, 1);
      if (st == RADIOLIB_ERR_NONE) _gfsk = false;
      if (st == RADIOLIB_ERR_NONE) st = setSyncWord(RADIOLIB_LR2021_LORA_SYNC_WORD_PRIVATE);
      if (st == RADIOLIB_ERR_NONE) st = setCRC(2);
      if (st == RADIOLIB_ERR_NONE) st = explicitHeader();
      if (st == RADIOLIB_ERR_NONE) setRxBoostedGainMode(isHighFreqPath() ? _rx_gain_hf : _rx_gain_lf);
      MESH_DEBUG_PRINTLN("CustomLR2021: LoRa -> %d", st);
      return st == RADIOLIB_ERR_NONE;
    }

    void setPreambleMillis(uint32_t preambleMillis) {
      _preambleMillis = preambleMillis;
      MESH_DEBUG_PRINTLN("Set _preambleMillis=%u", _preambleMillis);
    }
    void setMaxPayloadMillis(uint32_t payloadMillis) {
      _maxPayloadMillis = payloadMillis;
      MESH_DEBUG_PRINTLN("Set _maxPayloadMillis=%u", _maxPayloadMillis);
    }


    uint8_t getSpreadingFactor() const { return spreadingFactor; }
};