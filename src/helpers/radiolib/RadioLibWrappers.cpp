
#define RADIOLIB_STATIC_ONLY 1
#include "RadioLibWrappers.h"

#define STATE_IDLE       0
#define STATE_RX         1
#define STATE_TX_WAIT    3
#define STATE_TX_DONE    4
#define STATE_INT_READY 16

#define NUM_NOISE_FLOOR_SAMPLES  64
#define SAMPLING_THRESHOLD  14

// With rx power save on, the noise floor is sampled in one short burst of continuous receive at this
// interval, instead of every loop (each RSSI read would wait for the next listen window).
#ifndef RXPS_NOISE_FLOOR_INTERVAL_MS
  #define RXPS_NOISE_FLOOR_INTERVAL_MS  60000
#endif

static volatile uint8_t state = STATE_IDLE;

// this function is called when a complete packet
// is transmitted by the module
static
#if defined(ESP8266) || defined(ESP32)
  ICACHE_RAM_ATTR
#endif
void setFlag(void) {
  // we sent a packet, set the flag
  state |= STATE_INT_READY;
}

#ifdef RADIO_IRQ_POLL
// DIO1 is not on a pin of the processor (on the T-Display P4 it hangs on an I2C expander): instead of its interrupt the
// flags of the chip are asked over SPI, each time somebody wants to know.
void RadioLibWrapper::pollIrq() {
  if ((state & STATE_INT_READY) || (state != STATE_RX && state != STATE_TX_WAIT)) return;
  if (state == STATE_TX_WAIT ? _radio->checkIrq(RADIOLIB_IRQ_TX_DONE) == 1 || _radio->checkIrq(RADIOLIB_IRQ_TIMEOUT) == 1
                             : _radio->checkIrq(RADIOLIB_IRQ_RX_DONE) == 1) setFlag();
}
#endif

void RadioLibWrapper::begin() {
#if !defined(STM32_PLATFORM)
  if (_board->getStartupReason() != BD_STARTUP_RX_PACKET) checkBusyLine();   // else a packet waits in the chip
#endif
  _radio->setPacketReceivedAction(setFlag);  // this is also SentComplete interrupt
  _preamble_sf = getSpreadingFactor();
  _radio->setPreambleLength(preambleLengthForSF(_preamble_sf)); // longer preamble for lower SF improves reliability
  state = STATE_IDLE;

  if (_board->getStartupReason() == BD_STARTUP_RX_PACKET) {  // received a LoRa packet (while in deep sleep)
    setFlag(); // LoRa packet is already received
  }

  _noise_floor = 0;
  _threshold = 0;
  _cad_enabled = false;

  // start average out some samples
  _num_floor_samples = 0;
  _floor_sample_sum = 0;
}

uint32_t RadioLibWrapper::getRngSeed() {
  return _radio->random(0x7FFFFFFF);
}

void RadioLibWrapper::setTxPower(int8_t dbm) {
  _tx_dbm = dbm;
  idle();   // configure in STANDBY (some chips go there anyway); the next recvRaw() restarts RX
  _radio->setOutputPower(dbm);
}

void RadioLibWrapper::idle() {
  _radio->standby();
  _rx_duty = false;
  state = STATE_IDLE;   // need another startReceive()
}

void RadioLibWrapper::triggerNoiseFloorCalibrate(int threshold) {
  _threshold = threshold;
  if (_rxps_level != RXPS_LEVEL_OFF) {
    // per-loop RSSI reads would each stall on BUSY until the next listen window
    if ((int32_t)(millis() - _rxps_next_cal) >= 0) {
      _rxps_cal_due = true;
      _rxps_next_cal = millis() + RXPS_NOISE_FLOOR_INTERVAL_MS;
    }
    if (_rx_duty) return;
  }
  if (_num_floor_samples >= NUM_NOISE_FLOOR_SAMPLES) {  // ignore trigger if currently sampling
    _num_floor_samples = 0;
    _floor_sample_sum = 0;
  }
}

void RadioLibWrapper::doResetAGC() {
  _radio->sleep();  // warm sleep to reset analog frontend
}

void RadioLibWrapper::resetAGC() {
  if (_fsk) return;   // its warm sleep may lose the GFSK sync word, CRC and whitening registers; the stay is short
#ifdef RADIO_IRQ_POLL
  pollIrq();   // a packet that has just come in must not be lost to the reset
#endif
  // make sure we're not mid-receive of packet!
  if ((state & STATE_INT_READY) != 0 || isReceivingPacket()) return;

  doResetAGC();
  _rx_duty = false;
  state = STATE_IDLE;   // trigger a startReceive()

  // Reset noise floor sampling so it reconverges from scratch.
  // Without this, a stuck _noise_floor of -120 makes the sampling threshold
  // too low (-106) to accept normal samples (~-105), self-reinforcing the
  // stuck value even after the receiver has recovered.
  _noise_floor = 0;
  _num_floor_samples = 0;
  _floor_sample_sum = 0;
}

void RadioLibWrapper::sleepRadio() {
  // SX126x: REG_RX_GAIN (0x08AC) is not kept in a warm sleep (boosted 0x96 -> 0x94), so doResetAGC()
  // would read "not boosted" afterwards: remember it here and put it back in wakeRadio()
  _sleep_rx_boost = supportsRxBoostedGain() && getRxBoostedGainMode();
  _radio->sleep();      // SX126x/SX127x/LR11x0: keeps the configuration
  _rx_duty = false;
  state = STATE_IDLE;
}

void RadioLibWrapper::wakeRadio() {
  _radio->standby();
  if (busyLine() == 0) delay(5);   // awake only a while after this, and nothing says when
  if (_sleep_rx_boost) setRxBoostedGainMode(true);
  doResetAGC();         // SX126x: recalibrates (keeps the RX gain just put back)
  _rx_duty = false;
  state = STATE_IDLE;   // the next recvRaw() starts receiving
  _noise_floor = 0;
  _num_floor_samples = 0;
  _floor_sample_sum = 0;
#ifndef NO_RX_POWERSAVE
  _rxps_next_cal = millis();   // duty-cycled receive: measure the noise floor again at once, not in 60 s
#endif
}

bool RadioLibWrapper::sampleIdleRSSI(float& rssi) {
  if (_rx_duty) return false;   // the chip sleeps between listen windows: no live RSSI to read
  if (state != STATE_RX || isReceivingPacket()) return false;
  rssi = getCurrentRSSI();
  return true;
}

bool RadioLibWrapper::sampleFreqRSSI(float freq, float orig_freq, float bw, uint8_t sf, uint8_t cr, float& rssi) {
  if (_rx_duty) return false;
#ifdef RADIO_IRQ_POLL
  pollIrq();   // a packet that has just come in must not be lost to the standby
#endif
  if (state != STATE_RX || isReceivingPacket()) return false;
  _radio->standby();
  state = STATE_IDLE;   // a failed startReceive() below leaves it so, and recvRaw() tries again
  setParams(freq, bw, sf, cr);
  bool ok = _radio->startReceive() == RADIOLIB_ERR_NONE;   // continuous: never rx power save on the scanned one
  if (ok) {
    state = STATE_RX;
    delay(2);
    rssi = getCurrentRSSI();
  }
  _radio->standby();
  state = STATE_IDLE;
  setParams(orig_freq, bw, sf, cr);
  startRecv();   // back on the channel; rx power save again where it is on
  return ok;   // false: no reading on that frequency
}

void RadioLibWrapper::loop() {
#if SIDE_FSK
  if (_fsk) fskWatchRx();
#endif
  if (_rxps_rearm && state == STATE_RX && !isReceivingPacket()) {
    _rxps_rearm = false;
    tryStartRxDuty();   // stays in continuous receive if this fails
  }
  if (_rx_duty) {
    if (_rxps_cal_due && state == STATE_RX) rxpsNoiseFloorBurst();
    return;
  }
  if (state == STATE_RX && _num_floor_samples < NUM_NOISE_FLOOR_SAMPLES) {
    if (!isReceivingPacket()) {
      int rssi = getCurrentRSSI();
      if (rssi < _noise_floor + SAMPLING_THRESHOLD) {  // only consider samples below current floor + sampling THRESHOLD
        _num_floor_samples++;
        _floor_sample_sum += rssi;
      }
    }
  } else if (_num_floor_samples >= NUM_NOISE_FLOOR_SAMPLES && _floor_sample_sum != 0) {
    _noise_floor = _floor_sample_sum / NUM_NOISE_FLOOR_SAMPLES;
    if (_noise_floor < -120) {
      _noise_floor = -120;    // clamp to lower bound of -120dBi
    }
    _floor_sample_sum = 0;

    #ifdef MESH_DEBUG_NOISE_FLOOR
    MESH_DEBUG_PRINTLN("RadioLibWrapper: noise_floor = %d", (int)_noise_floor);
    #endif
  }
}

bool RadioLibWrapper::tryStartRxDuty() {
  _rx_duty = false;
#ifdef NO_RX_POWERSAVE
  return false;
#else
  if (_rxps_level == RXPS_LEVEL_OFF) return false;
  if (_rxps_suspend) return false;   // LoRa side-channel OTA: listen all the time
  if (busyLine() == 0) return false;   // the BUSY line stopped working: it tells when the chip sleeps
  if (_fsk) return false;   // GFSK side channel (LoRa OTA): the duty timing is LoRa's, listen all the time

  RxDutyTiming t;
  if (getRxPowerSaveTiming(&t) != RXPS_OK) return false;   // no room at these radio params: continuous receive
  int err = startRxDutyCycle(t.rx_us, t.sleep_us);
  if (err != RADIOLIB_ERR_NONE) {
    MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startRxDutyCycle(%d)", err);
    return false;
  }
  _rx_duty = true;
  state = STATE_RX;
  return true;
#endif
}

RxDutyResult RadioLibWrapper::getRxPowerSaveTiming(RxDutyTiming* t) {
#ifdef NO_RX_POWERSAVE
  return RXPS_ERR_PARAMS;
#endif
  uint8_t sf; float bw; uint32_t transition_us;
  if (_rxps_level == RXPS_LEVEL_OFF || !rxDutyInputs(sf, bw, transition_us)) return RXPS_ERR_PARAMS;
  // the preamble every MeshCore node sends at this SF
  return calcRxDutyTiming(sf, bw, preambleLengthForSF(sf), _rxps_level, transition_us, t);
}

void RadioLibWrapper::suspendRxDuty(bool suspend) {
#ifndef NO_RX_POWERSAVE
  if (_rxps_suspend == suspend) return;
  _rxps_suspend = suspend;
  if (_rx_duty) {   // re-arm: recvRaw() starts the other receive mode
    _rx_duty = false;
    if (state == STATE_RX) state = STATE_IDLE;
  } else if (!suspend && state == STATE_RX) {
    _rxps_rearm = true;   // continuous receive since the suspend: back to duty-cycled once nothing is coming in
  }
#endif
}

bool RadioLibWrapper::setRxPowerSave(uint8_t level) {
#ifdef NO_RX_POWERSAVE
  return level == RXPS_LEVEL_OFF;
#endif
  if (level > RXPS_LEVEL_MAX) return false;
  if (level != RXPS_LEVEL_OFF && !supportsRxPowerSave()) return false;
  _rxps_level = level;
  if (level == RXPS_LEVEL_OFF) {
    _rxps_rearm = false;
    _rxps_cal_due = false;
    if (_rx_duty) {
      _rx_duty = false;
      if (state == STATE_RX) state = STATE_IDLE;   // recvRaw() restarts continuous receive
      _num_floor_samples = 0;                      // and the normal noise floor sampling
      _floor_sample_sum = 0;
    }
  } else {
    if (_num_floor_samples < NUM_NOISE_FLOOR_SAMPLES) {   // drop a half-done per-loop sampling run
      _num_floor_samples = NUM_NOISE_FLOOR_SAMPLES;
      _floor_sample_sum = 0;
    }
    _rxps_next_cal = millis();
    if (state == STATE_RX) {
      if (_rx_duty) state = STATE_IDLE;   // new level: re-arm with new timing
      else _rxps_rearm = true;            // switch over once nothing is being received
    }
  }
  return true;
}

// Samples the noise floor in one burst of continuous receive, then goes back to duty-cycled receive.
// If a packet starts during the burst the radio stays in continuous receive until it is done
// (recvRaw() re-arms afterwards).
void RadioLibWrapper::rxpsNoiseFloorBurst() {
  _rxps_cal_due = false;
#ifdef NO_RX_POWERSAVE
  return;
#endif
  if (_radio->startReceive() != RADIOLIB_ERR_NONE) {
    _rx_duty = false;
    state = STATE_IDLE;   // recvRaw() retries
    return;
  }
  _rx_duty = false;
  state = STATE_RX;
  delayMicroseconds(500);   // let the RSSI settle

  int32_t sum = 0;
  int n = 0;
  for (int i = 0; i < NUM_NOISE_FLOOR_SAMPLES * 2 && n < NUM_NOISE_FLOOR_SAMPLES; i++) {
    if (isReceivingPacket()) {
      _rxps_rearm = true;
      return;
    }
    int rssi = getCurrentRSSI();
    if (rssi < _noise_floor + SAMPLING_THRESHOLD) {
      sum += rssi;
      n++;
    }
    delayMicroseconds(250);
  }
  if (n >= NUM_NOISE_FLOOR_SAMPLES / 4) {
    _noise_floor = sum / n;
    if (_noise_floor < -120) _noise_floor = -120;
    #ifdef MESH_DEBUG_NOISE_FLOOR
    MESH_DEBUG_PRINTLN("RadioLibWrapper: noise_floor = %d (rx power save burst)", (int)_noise_floor);
    #endif
  }
  if (!tryStartRxDuty()) _rxps_rearm = true;
}

bool RadioLibWrapper::isReceiving() {
  // In duty-cycled receive an SPI access can wake the chip into standby (see SX126xRxDuty.h), leaving
  // it deaf. Then nothing was being received: start a fresh listen window before checking.
  if (_rx_duty && state == STATE_RX && !radioIsInRx()) {
    tryStartRxDuty();
  }
  if (isReceivingPacket()) return true;

  return isChannelActive();
}

void RadioLibWrapper::startRecv() {
  if (tryStartRxDuty()) return;
  #if defined(USE_LR2021)
  if (chipIsLr2021()) _radio->standby(); // without this LR2021 can throw -706 when calling startReceive after hardware CAD when side detectors are enabled
  #endif
  int err = _radio->startReceive();
  if (err == RADIOLIB_ERR_NONE) {
    state = STATE_RX;
  } else {
    MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startReceive(%d)", err);
  }
}

bool RadioLibWrapper::isInRecvMode() const {
  return (state & ~STATE_INT_READY) == STATE_RX;
}

int RadioLibWrapper::recvRaw(uint8_t* bytes, int sz) {
  int len = 0;
  pollIrq();
  if (state & STATE_INT_READY) {
    len = _radio->getPacketLength();
    if (len > 0) {
      if (len > sz) { len = sz; }
      int err = _radio->readData(bytes, len);
      if (err == RADIOLIB_ERR_NONE && !_fsk && !lastRxHadCRC()) {   // GFSK: always with CRC (readData checked it)
        err = RADIOLIB_ERR_LORA_HEADER_DAMAGED;  // header says no CRC, so the payload was never checked
      }
      _rxps_cached = _rx_duty;
      if (_rx_duty) {
        // read now: after the re-arm below each read would stall until the next listen window
        _rxps_rssi = _radio->getRSSI();
        _rxps_snr = _radio->getSNR();
      }
      if (err != RADIOLIB_ERR_NONE) {
        MESH_DEBUG_PRINTLN("RadioLibWrapper: error: readData(%d)", err);
        len = 0;
        n_recv_errors++;
#if SIDE_FSK
        if (_fsk) _fs.rx_err++;
#endif
      } else {
#if SIDE_FSK
        if (_fsk) { _fs.rx++; _fs.rssi = (int16_t)_radio->getRSSI(); }
#endif
      //  Serial.print("  readData() -> "); Serial.println(len);
        n_recv++;
      }
    }
    #if defined(USE_LR2021)
    if (chipIsLr2021()) {
      // LR2021 stays in continuous Rx after readData, calling startReceive when not in standby throws -706 errors.
      // A duty-cycled receive ends with the packet (the chip falls back to standby): re-arm it below.
      state = _rx_duty ? STATE_IDLE : STATE_RX;
      _radio->clearIrqFlags(RADIOLIB_LR2021_IRQ_RX_DONE);   // upstream PR #3512: never get stuck on a stale RX_DONE
    } else
    #endif
    state = STATE_IDLE;   // need another startReceive()
  }

  if (state != STATE_RX && !tryStartRxDuty()) {
    int err = _radio->startReceive();
    if (err == RADIOLIB_ERR_NONE) {
      state = STATE_RX;
    } else {
#if SIDE_FSK
      if (_fsk) _fs.rx_fail++;
#endif
      MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startReceive(%d)", err);
    }
  }
  return len;
}

uint32_t RadioLibWrapper::getEstAirtimeFor(int len_bytes) {
  uint32_t ms = (_radio->getTimeOnAir(len_bytes) + 999) / 1000;   // round up
  if (_fsk && ms < 5) ms = 5;   // GFSK floor
  return ms;
}

bool RadioLibWrapper::startSendRaw(const uint8_t* bytes, int len) {
  _rx_duty = false;    // the transmit ends the receive; recvRaw() re-arms afterwards
  prepareTransmit();   // SPI work in standby, before an external PA/FEM is switched to TX
  _board->onBeforeTransmit();
  // the state first: a TX_DONE that comes before startTransmit() returns (an interrupt that holds the CPU a few
  // ms, a short GFSK packet) then still finds its flag; set after, it would wipe it and wait for the timeout
  state = STATE_TX_WAIT;
  int err = _radio->startTransmit((uint8_t *) bytes, len);
#if SIDE_FSK
  if (_fsk) { if (err == RADIOLIB_ERR_NONE) _fs.tx++; else _fs.tx_fail++; }
#endif
  if (err == RADIOLIB_ERR_NONE) return true;
  MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startTransmit(%d)", err);
  idle();   // trigger another startRecv()
  _board->onAfterTransmit();
  return false;
}

bool RadioLibWrapper::isSendComplete() {
  pollIrq();
  if (state & STATE_INT_READY) {
    state = STATE_IDLE;
    n_sent++;
    return true;
  }
  return false;
}

void RadioLibWrapper::onSendFinished() {
#if SIDE_FSK
  if (_fsk && state == STATE_TX_WAIT) {   // no TX_DONE in time
    _fs.tx_fail++;
    uint8_t st = 0;
    if (chipState(_fs.irq, st, _fs.errs)) _fs.mode = (st >> 4) & 7;
  }
#endif
  _radio->finishTransmit();
  _board->onAfterTransmit();
  state = STATE_IDLE;
}

int16_t RadioLibWrapper::performChannelScan() {
  return _radio->scanChannel();
}

bool RadioLibWrapper::isChannelActive() {
  // int.thresh: RSSI-based interference detection (relative to noise floor)
  if (_threshold != 0 && getCurrentRSSI() > _noise_floor + _threshold) return true;

  // cad: hardware channel activity detection (LoRa only: in GFSK the scan fails and would always say busy)
  if (_cad_enabled && !_fsk) {
    int16_t result = performChannelScan();
    // scanChannel() triggers DIO interrupt (CAD done) which sets STATE_INT_READY
    // via setFlag() ISR. Clear it before restarting RX so recvRaw() doesn't
    // try to read a non-existent packet and count a spurious recv error.
    state = STATE_IDLE;
    startRecv();
    if (result != RADIOLIB_CHANNEL_FREE) return true;
  }

  return false;
}

float RadioLibWrapper::getLastRSSI() const {
  return _rxps_cached ? _rxps_rssi : _radio->getRSSI();
}
float RadioLibWrapper::getLastSNR() const {
  return _rxps_cached ? _rxps_snr : _radio->getSNR();
}

// Approximate SNR threshold per SF for successful reception (based on Semtech datasheets)
static float snr_threshold[] = {
    -7.5,  // SF7 needs at least -7.5 dB SNR
    -10,   // SF8 needs at least -10 dB SNR
    -12.5, // SF9 needs at least -12.5 dB SNR
    -15,  // SF10 needs at least -15 dB SNR
    -17.5,// SF11 needs at least -17.5 dB SNR
    -20   // SF12 needs at least -20 dB SNR
};

float RadioLibWrapper::packetScoreInt(float snr, int sf, int packet_len) {
  if (sf < 7) return 0.0f;

  if (snr < snr_threshold[sf - 7]) return 0.0f;    // Below threshold, no chance of success

  auto success_rate_based_on_snr = (snr - snr_threshold[sf - 7]) / 10.0;
  auto collision_penalty = 1 - (packet_len / 256.0);   // Assuming max packet of 256 bytes

  return max(0.0, min(1.0, success_rate_based_on_snr * collision_penalty));
}

PacketMillis RadioLibWrapper::calcMaxPacketMillis(uint8_t sf, float bw, uint8_t cr, uint8_t preambleSymbols) {
  // based on RadioLib's calculateTimeOnAir()
  uint32_t tsym_us = ((uint32_t)10000 << sf) / (bw * 10);
  uint32_t sfCoeff1_x4 = (sf == 5 || sf == 6) ? 25 : 17; // 6.25 : 4.25, semtech magic numbers to account for sync word + sfd

  // preamble + syncword + sfd + header
  uint32_t preamble_us = (((preambleSymbols + 8) * 4 + sfCoeff1_x4) * tsym_us) / 4;

  // airtime for max packet at current radio settings
  uint32_t total_us   = _radio->getTimeOnAir(MAX_TRANS_UNIT);
  // airtime for payload only (no preamble, header or SOF)
  uint32_t payload_us = total_us > preamble_us ? total_us - preamble_us : 4000000; // fallback to 4 secs at worst case (in us)
  // rescale payload_us for max possible CR
  if (cr >= 5 && cr < 8) { payload_us = (payload_us * 8) / cr; }

  return PacketMillis {(preamble_us + 999) / 1000, (payload_us + 999) / 1000};
}

#if SIDE_FSK
bool RadioLibWrapper::fskSetParams(float freq, float bw, uint8_t sf, uint8_t cr) {
  if (sf == 0) {
    if (!_fsk || bw != _fsk_kbps) {   // not a renewed lease
      _fs = FskStats();
      _fs.kbps = bw;
      _fs.since = millis();
    }
    _fsk_pre = _fsk_sync = false;
    _fsk = true;   // also when it fails half way: the way back to LoRa then sets the packet type again
    if (fskSupported() && enterFsk(freq, bw)) {
      _fsk_kbps = bw;
      resetNoiseFloor();   // a wider receiver: another floor
      MESH_DEBUG_PRINTLN("RadioLibWrapper: GFSK %.3f MHz %.1f kbps", freq, bw);
      return true;
    }
    MESH_DEBUG_PRINTLN("RadioLibWrapper: GFSK %.3f MHz %.1f kbps refused", freq, bw);
    _fs.refused = true;
    if (_lora_sf != 0) {
      setParams(_lora_freq, _lora_bw, _lora_sf, _lora_cr);   // leaves GFSK (_fsk was set) and puts LoRa back
    } else {
      leaveFsk();      // no LoRa settings yet (before the first setParams): at least LoRa packets again
      _fsk = false;
    }
    return true;
  }
  _lora_freq = freq; _lora_bw = bw; _lora_sf = sf; _lora_cr = cr;
  if (_fsk) {
    _fs.ms = millis() - _fs.since;
    _fs.floor = _noise_floor;
    leaveFsk();
    _fsk = false;
    _fsk_kbps = 0;
    resetNoiseFloor();
  }
  return false;
}

// A preamble that is only noise (the 16-bit detector finds one now and then) can leave the SX126x receiver holding
// its gain and bit timing, deaf to the real packet: no sync word soon after it, or no packet after the sync word,
// and the receive starts afresh. Runs before the chips' own isReceiving(), which only clears the flags.
void RadioLibWrapper::fskWatchRx() {
  if (state != STATE_RX) { _fsk_pre = _fsk_sync = false; return; }
  uint32_t now = millis();
  if (_radio->checkIrq(RADIOLIB_IRQ_SYNC_WORD_VALID) == 1) {
    if (!_fsk_sync) { _fsk_sync = true; _fsk_pre_at = now; _fs.sync++; }
    if (now - _fsk_pre_at < sideFskPayloadMs(_fsk_kbps)) return;
  } else if (_radio->checkIrq(RADIOLIB_IRQ_PREAMBLE_DETECTED) == 1) {
    if (!_fsk_pre) { _fsk_pre = true; _fsk_pre_at = now; _fs.pre++; }
    if (now - _fsk_pre_at < sideFskPreambleMs(_fsk_kbps)) return;
  } else {
    _fsk_pre = _fsk_sync = false;
    return;
  }
  _fsk_pre = _fsk_sync = false;
  pollIrq();                       // without the DIO1 interrupt nobody has asked yet
  if (state != STATE_RX) return;   // the packet came just now
  _radio->standby();
  state = STATE_IDLE;              // recvRaw() starts the receive again, in this same loop
}

void RadioLibWrapper::formatFskStats(char* out, size_t size) const {
  if (_fs.kbps == 0) { snprintf(out, size, "> not used since the start"); return; }
  uint32_t ms = _fsk ? millis() - _fs.since : _fs.ms;
  snprintf(out, size, "> %s%dk %us, tx %u/%u, rx %u/%u, pre %u, sync %u, rxfail %u, nf %d, rssi %d",
           _fs.refused ? "REFUSED " : "", (int)_fs.kbps, (unsigned)(ms / 1000), _fs.tx, _fs.tx_fail, _fs.rx, _fs.rx_err,
           _fs.pre, _fs.sync, _fs.rx_fail, _fsk ? _noise_floor : _fs.floor, _fs.rssi);
  size_t n = strlen(out);
  if (_fs.mode && n < size) snprintf(out + n, size - n, ", m%u i%x e%x", _fs.mode, _fs.irq, _fs.errs);
}

#if SIDE_FSK_TEST
// Per try: "<name> <ms until the chip said it sends>/<ms until TX_DONE, - none in 250 ms> m<mode> i<irq> e<errors>",
// the last three before the send is ended. Modes: 2 standby RC, 3 standby XOSC, 4 FS, 5 RX, 6 TX.
void RadioLibWrapper::fskSelfTest(char* out, size_t size) {
  static const struct { const char* name; float bw; uint8_t sf, cr; } TRIES[] = {
    { "SF5", 250, 5, 5 }, { "50k", 50, 0, 0 }, { "10k", 10, 0, 0 }, { "100k", 100, 0, 0 } };
  uint8_t pkt[32];
  memset(pkt, 0xFF, sizeof(pkt));   // not a version any node takes
  idle();
  size_t n = snprintf(out, size, "> busy %uus;", (unsigned)busyTestUs());
  for (auto& t : TRIES) {
    if (n >= size) return;
    setParams(869.525f, t.bw, t.sf, t.cr);
    if (t.sf == 0 && !_fsk) { n += snprintf(out + n, size - n, " %s refused;", t.name); continue; }
    uint32_t start = micros();
    if (!startSendRaw(pkt, sizeof(pkt))) { n += snprintf(out + n, size - n, " %s no start;", t.name); continue; }
    uint32_t sending = micros() - start, done = 0;
    while (done < 250000) {
      pollIrq();
      if (state & STATE_INT_READY) break;
      yield();
      done = micros() - start;
    }
    bool ok = (state & STATE_INT_READY) != 0;
    uint16_t irq = 0, errs = 0; uint8_t st = 0;
    chipState(irq, st, errs);
    if (ok) state = STATE_IDLE;
    onSendFinished();
    n += snprintf(out + n, size - n, " %s %u/", t.name, (unsigned)(sending / 1000));
    if (n >= size) return;
    if (ok) n += snprintf(out + n, size - n, "%u", (unsigned)(done / 1000)); else n += snprintf(out + n, size - n, "-");
    if (n >= size) return;
    n += snprintf(out + n, size - n, " m%u i%x e%x;", (st >> 4) & 7, irq, errs);
  }
}
#endif
#endif
