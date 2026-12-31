#pragma once

#include "SideFskConfig.h"

#include <Mesh.h>
#include <RadioLib.h>
#include "RxDutyCycle.h"

#ifdef USE_CC310_HW_CRYPTO
#include <Adafruit_nRFCrypto.h>
#endif
struct PacketMillis {
  uint32_t preambleMillis;  // preamble-detect -> header-valid deadline
  uint32_t payloadMillis;   // header-valid   -> rx-done deadline
};

class RadioLibWrapper : public mesh::Radio {
protected:
  PhysicalLayer* _radio;
  mesh::MainBoard* _board;
  uint32_t n_recv, n_sent, n_recv_errors;
  int16_t _noise_floor, _threshold;
  bool _cad_enabled;
  uint16_t _num_floor_samples;
  int32_t _floor_sample_sum;
  uint8_t _preamble_sf;

  // rx power save (receive duty cycle, `set radio.rxps`); level 0 = off, behaviour unchanged.
  // Ported from Dutch-MeshCore a12967fe (docs/rx_power_save.md).
  uint8_t _rxps_level = 0;
  bool _rx_duty = false;        // the current receive was started duty-cycled
  bool _rxps_rearm = false;     // left duty cycle for a noise floor burst, go back when idle
  bool _rxps_cal_due = false;
  bool _rxps_suspend = false;   // continuous receive for now (LoRa side-channel OTA), level kept
  bool _rxps_cached = false;    // last packet's RSSI/SNR were read before re-arming
  uint32_t _rxps_next_cal = 0;
  float _rxps_rssi = 0, _rxps_snr = 0;

  void idle();
  void startRecv();
  bool tryStartRxDuty();
  void rxpsNoiseFloorBurst();
  // radio-specific hooks for rx power save; defaults = unsupported
  virtual bool rxDutyInputs(uint8_t& sf, float& bw_khz, uint32_t& transition_us) { return false; }
  virtual int16_t startRxDutyCycle(uint32_t rx_us, uint32_t sleep_us) { return RADIOLIB_ERR_UNSUPPORTED; }
  virtual bool radioIsInRx() { return false; }
  float packetScoreInt(float snr, int sf, int packet_len);
  virtual bool isReceivingPacket() =0;
#if defined(USE_LR2021)   // only there: a vtable slot in every wrapper costs flash that the STM32 builds do not have
  virtual bool chipIsLr2021() const { return false; }   // a firmware may carry the wrappers of more than one chip
#endif
#ifdef RADIO_IRQ_POLL
  void pollIrq();
#else
  void pollIrq() { }
#endif
  virtual bool lastRxHadCRC() { return true; }
  virtual void doResetAGC();
  // runs just before each transmit: chips that can lose their PA settings re-apply them here
  virtual void prepareTransmit() { }
  int8_t _tx_dbm = INT8_MAX;        // last setTxPower() (INT8_MAX = not set yet), re-applied before a transmit
  uint32_t n_tx_repairs = 0;        // transmits where a PA register had lost its value
  bool _sleep_rx_boost = false;     // RX boosted gain before sleepRadio(): a warm sleep resets that register
  uint16_t _last_dev_errors = 0;    // last non-zero device error flags seen before a transmit

  // GFSK side channel (see SX126xFsk.h): setParams() with sf 0 asks for GFSK, bw is then the bit rate in kbps
#if SIDE_FSK
  bool _fsk = false;                // the chip runs (or was being switched to) GFSK
#else
  static constexpr bool _fsk = false;   // GFSK left out of this build: every GFSK branch folds away
#endif
  float _fsk_kbps = 0;
  float _lora_freq = 0, _lora_bw = 0;   // the last LoRa settings, to go back to when GFSK cannot be set
  uint8_t _lora_sf = 0, _lora_cr = 0;
  // chips that can do GFSK: from standby to GFSK (false: a setting failed) and back to LoRa packets
#if SIDE_FSK
  virtual bool enterFsk(float freq, float kbps) { return false; }
  virtual bool leaveFsk() { return true; }
#endif
  // the start of a chip's setParams(): true when it was a GFSK request (done, or refused and the last LoRa
  // settings put back), false: go on with these LoRa settings (GFSK is left first when it was on)
#if SIDE_FSK
  bool fskSetParams(float freq, float bw, uint8_t sf, uint8_t cr);
#else
  bool fskSetParams(float, float, uint8_t, uint8_t) { return false; }
#endif
  void resetNoiseFloor() {
    _noise_floor = 0; _num_floor_samples = 0; _floor_sample_sum = 0;
#ifndef NO_RX_POWERSAVE
    _rxps_next_cal = millis();   // duty-cycled receive: measure the floor again at once
#endif
  }
#if SIDE_FSK
  // the last (or current) time on GFSK, for `get gfsk`: whether anything was sent and heard there
  struct FskStats {
    float kbps = 0;
    uint32_t since = 0, ms = 0;
    uint16_t tx = 0, tx_fail = 0, rx = 0, rx_err = 0, pre = 0, sync = 0, rx_fail = 0;
    int16_t floor = 0, rssi = 0;
    uint16_t irq = 0, errs = 0;   // the chip's state at the last send without TX_DONE
    uint8_t mode = 0;
    bool refused = false;
  } _fs;
  uint32_t _fsk_pre_at = 0;         // preamble (or sync word) seen, no packet yet
  bool _fsk_pre = false, _fsk_sync = false;
  void fskWatchRx();
#endif
  // GFSK has no SNR in its packet status: RSSI over the noise floor (a guess before the floor is known)
  float fskSnr(float rssi) const { return rssi - (_noise_floor != 0 ? _noise_floor : -105); }

public:
  RadioLibWrapper(PhysicalLayer& radio, mesh::MainBoard& board)
    : _radio(&radio), _board(&board), _preamble_sf(0) {
    n_recv = n_sent = n_recv_errors = 0;
  }

  void begin() override;
  virtual void powerOff() { _radio->sleep(); }
  int recvRaw(uint8_t* bytes, int sz) override;
  uint32_t getEstAirtimeFor(int len_bytes) override;
  bool startSendRaw(const uint8_t* bytes, int len) override;
  bool isSendComplete() override;
  void onSendFinished() override;
  bool isInRecvMode() const override;
  bool isChannelActive();

  bool isReceiving() override;

  virtual void setParams(float freq, float bw, uint8_t sf, uint8_t cr) = 0;
  // false when the chip cannot use these settings (setParams() would silently keep the old ones)
  // sf 0 is GFSK (bw = kbps): only chips that say fskSupported()
  virtual bool paramsSupported(float freq, float bw, uint8_t sf, uint8_t cr) const { return sf != 0 || (SIDE_FSK && fskSupported()); }
#if SIDE_FSK
  virtual bool fskSupported() const { return false; }
#else
  bool fskSupported() const { return false; }
#endif
  bool isFsk() const { return _fsk; }
#if SIDE_FSK
  void formatFskStats(char* out, size_t size) const;
#if SIDE_FSK_TEST
  // `gfsk test`: one packet on LoRa SF5 / 250 kHz and on GFSK 50, 10 and 100 kbps, no other device needed. Blocks for
  // up to ~1 s; leaves the radio on the last settings (the caller sets its own again)
  void fskSelfTest(char* out, size_t size);
  virtual uint32_t busyTestUs() { return 0; }   // how long BUSY is high for a calibration; 0: the line does not work
#endif
  // IRQ flags, status byte and device errors of the chip; false: not read on this chip
  virtual bool chipState(uint16_t& irq, uint8_t& status, uint16_t& errs) { return false; }
#endif
  // the LoRa bandwidths of the SX126x/SX127x families, in kHz
  static bool isStandardLoRaBandwidth(float bw) {
    static const float BWS[] = { 7.8f, 10.4f, 15.6f, 20.8f, 31.25f, 41.7f, 62.5f, 125.0f, 250.0f, 500.0f };
    for (float b : BWS) if (bw > b - 0.05f && bw < b + 0.05f) return true;
    return false;
  }
  uint32_t getRngSeed();
  void setTxPower(int8_t dbm);

  virtual float getCurrentRSSI() =0;
  // RSSI of an idle channel (diagnose): false while a packet is coming in or going out, or not in RX
  bool sampleIdleRSSI(float& rssi);
  // Brief RSSI sample at another frequency (band scan), restoring orig_freq immediately; false if busy or in RX power save
  bool sampleFreqRSSI(float freq, float orig_freq, float bw, uint8_t sf, uint8_t cr, float& rssi);
  virtual uint8_t getSpreadingFactor() const { return LORA_SF; }
  static uint16_t preambleLengthForSF(uint8_t sf) { return sf <= 8 ? 32 : 16; }
  void updatePreamble(uint8_t sf) { _preamble_sf = sf; _radio->setPreambleLength(preambleLengthForSF(sf)); }
  PacketMillis calcMaxPacketMillis(uint8_t sf, float bw, uint8_t cr, uint8_t preambleSymbols);
  virtual int16_t performChannelScan();

  int getNoiseFloor() const override { return _noise_floor; }
  void triggerNoiseFloorCalibrate(int threshold) override;
  void setCADEnabled(bool enable) override { _cad_enabled = enable; }
  void resetAGC() override;
  void sleepRadio() override;
  void wakeRadio() override;

  void loop() override;

  uint32_t getPacketsRecv() const { return n_recv; }
  uint32_t getPacketsRecvErrors() const { return n_recv_errors; }
  uint32_t getPacketsSent() const { return n_sent; }
  void resetStats() { n_recv = n_sent = n_recv_errors = 0; }
  uint32_t getTxRepairs() const { return n_tx_repairs; }
#if defined(STM32_PLATFORM)
  int busyLine() const { return -1; }
#else
  virtual void checkBusyLine() { }                  // at the start (SX126x)
  virtual int busyLine() const { return -1; }       // 1 works, 0 does not (see SX126xReset.h), -1 not checked on this radio
#endif
  uint16_t getLastDeviceErrors() const { return _last_dev_errors; }

  virtual float getLastRSSI() const override;
  virtual float getLastSNR() const override;

  float packetScore(float snr, int packet_len) override { return packetScoreInt(snr, 10, packet_len); }  // assume sf=10

  virtual bool supportsRxBoostedGain() const { return false; }
  virtual bool setRxBoostedGainMode(bool) { return false; }
  virtual bool getRxBoostedGainMode() const { return false; }

  // rx power save: SX126x receive duty cycle. Level 0 = off.
  virtual bool supportsRxPowerSave() const { return false; }
  bool setRxPowerSave(uint8_t level);   // false if unsupported or level out of range
  uint8_t getRxPowerSave() const { return _rxps_level; }
  void suspendRxDuty(bool suspend);   // true: listen all the time, false: back to the level
  RxDutyResult getRxPowerSaveTiming(RxDutyTiming* t);   // for the current radio params
  bool isRxDutyActive() const { return _rx_duty; }
  
  virtual bool configSideDetectors(const uint8_t sideDetSFs[], uint8_t num, float bw) { return false; }
};

/**
 * \brief  an RNG impl using the noise from the LoRa radio as entropy.
 *         NOTE: this is VERY SLOW!  Use only for things like creating new LocalIdentity
*/
class RadioNoiseListener : public mesh::RNG {
  PhysicalLayer* _radio;
public:
  RadioNoiseListener(PhysicalLayer& radio): _radio(&radio) { }

  void random(uint8_t* dest, size_t sz) override {
#ifdef USE_CC310_HW_CRYPTO
    nRFCrypto.Random.generate(dest, (uint16_t)sz);
    for (int i = 0; i < sz; i++) {
      dest[i] ^= _radio->randomByte() ^ (::random(0, 256) & 0xFF); // combine with Radio's entropy
    }
#else
    for (int i = 0; i < sz; i++) {
      dest[i] = _radio->randomByte() ^ (::random(0, 256) & 0xFF);
    }
#endif
  }
};
