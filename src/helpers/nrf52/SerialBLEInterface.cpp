#include "SerialBLEInterface.h"
#include <stdio.h>
#include <string.h>
#include "ble_gap.h"
#include "ble_hci.h"

// Magic numbers came from actual testing
#define BLE_HEALTH_CHECK_INTERVAL  10000  // Advertising watchdog check every 10 seconds
#define BLE_RETRY_THROTTLE_MS      250    // Throttle retries to 250ms when queue buildup detected
// A central that connects but never encrypts holds the only peripheral slot, and the SoftDevice
// does not advertise while it is held, so nobody else (not even the same phone's app) can connect
// until a restart. Seen when a phone comes back in range after minutes: the phone's Bluetooth
// stack reconnects to the bonded device in the background while the app is idle, and nothing
// ever touches the encrypted characteristics. Drop such a link and advertise again.
#ifndef BLE_SECURE_TIMEOUT_MS
#define BLE_SECURE_TIMEOUT_MS      15000  // connected but not encrypted
#endif
#ifndef BLE_PAIRING_TIMEOUT_MS
#define BLE_PAIRING_TIMEOUT_MS     90000  // a passkey is shown: the user is typing the PIN on the phone
#endif
// A bonded phone usually encrypts the background reconnect by itself (stored LTK), so the link
// looks secured although no app is using it. Bluefruit also restores the bonded peer's CCCDs, so
// "notifications on" proves nothing either. Every app sends a command right after connecting
// (MeshCore: APP_START), so a secured link that sends nothing is dropped as well.
#ifndef BLE_IDLE_SECURED_TIMEOUT_MS
#define BLE_IDLE_SECURED_TIMEOUT_MS 30000 // secured, but no frame from the phone yet
#endif

// Connection parameters (units: interval=1.25ms, timeout=10ms)
#define BLE_MIN_CONN_INTERVAL      12     // 15ms
#define BLE_MAX_CONN_INTERVAL      24     // 30ms
#define BLE_SLAVE_LATENCY          4
#define BLE_CONN_SUP_TIMEOUT       200    // 2000ms

// Advertising parameters
#define BLE_ADV_INTERVAL_MIN       32     // 20ms (units: 0.625ms)
#define BLE_ADV_INTERVAL_MAX       244    // 152.5ms (units: 0.625ms)
#define BLE_ADV_FAST_TIMEOUT       30     // seconds

// The second link (see BLE_MAX_LINKS) gets this long after connecting, a passkey or its last location
// write before it is dropped: the location app connects, writes and goes.
#ifndef BLE_AUX_IDLE_MS
#define BLE_AUX_IDLE_MS            20000
#endif
// advertising while one link is up (only to let the second in): slow, it costs current all the time
#define BLE_ADV_INTERVAL_BUSY      1636   // 1022.5 ms

// RX drain buffer size for overflow protection
#define BLE_RX_DRAIN_BUF_SIZE      32

static SerialBLEInterface* instance = nullptr;

// ask the central for our connection interval (Apple ignores the PPCP characteristic)
static void requestConnParams(uint16_t connection_handle) {
  ble_gap_conn_params_t conn_params;
  conn_params.min_conn_interval = BLE_MIN_CONN_INTERVAL;
  conn_params.max_conn_interval = BLE_MAX_CONN_INTERVAL;
  conn_params.slave_latency = BLE_SLAVE_LATENCY;
  conn_params.conn_sup_timeout = BLE_CONN_SUP_TIMEOUT;
  uint32_t err_code = sd_ble_gap_conn_param_update(connection_handle, &conn_params);
  (void)err_code;
  BLE_DEBUG_PRINTLN("Connection parameter update requested: err=%lu", (unsigned long)err_code);
}

static bool linkUp(uint16_t handle) {
  if (handle == BLE_CONN_HANDLE_INVALID) return false;
  BLEConnection* c = Bluefruit.Connection(handle);
  return c != nullptr && c->connected();
}

// start advertising again when a link is still free: Bluefruit does that by itself only when no
// link is left. With one link up it advertises slowly (it is only for the second central).
void SerialBLEInterface::advertiseIfRoom() {
#ifndef NO_PHONE_LOCATION
  if (!_isEnabled || _max_links < 2) return;
  uint8_t n = Bluefruit.Periph.connected();
  if (n >= _max_links) return;
  bool running = Bluefruit.Advertising.isRunning();
  if (n == 0) {
    Bluefruit.Advertising.setInterval(BLE_ADV_INTERVAL_MIN, BLE_ADV_INTERVAL_MAX);
    if (running) { Bluefruit.Advertising.stop(); running = false; }   // it may have restarted at the slow rate
  } else {
    Bluefruit.Advertising.setInterval(BLE_ADV_INTERVAL_BUSY, BLE_ADV_INTERVAL_BUSY);
  }
  if (!running) Bluefruit.Advertising.start(0);
#endif
}

void SerialBLEInterface::onConnect(uint16_t connection_handle) {
  BLE_DEBUG_PRINTLN("SerialBLEInterface: connected handle=0x%04X", connection_handle);
  if (instance) {
#ifndef NO_PHONE_LOCATION
    uint16_t cur = instance->_conn_handle;
    if (cur != BLE_CONN_HANDLE_INVALID && cur != connection_handle && linkUp(cur)) {
      // the first link is taken: this one is the second (location app), until it talks UART
      uint16_t aux = instance->_aux_handle;
      if (aux != BLE_CONN_HANDLE_INVALID && aux != connection_handle && linkUp(aux)) {
        sd_ble_gap_disconnect(connection_handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);   // no room
        return;
      }
      taskENTER_CRITICAL();
      instance->_aux_handle = connection_handle;
      instance->_aux_active = millis();
      instance->_aux_kick = false;
      taskEXIT_CRITICAL();
      instance->advertiseIfRoom();
      return;
    }
#endif
    instance->_conn_handle = connection_handle;
    instance->_isDeviceConnected = false;
    instance->_conn_started = millis();
    instance->_got_frame = false;
    instance->_secure_kick = false;
    instance->requestFlush();
    instance->advertiseIfRoom();
  }
}

// BLE callback task: the first link went away; a second link that is still up takes its place
void SerialBLEInterface::promoteAux(uint16_t gone) {
#ifndef NO_PHONE_LOCATION
  uint16_t aux = _aux_handle;
  if (aux == BLE_CONN_HANDLE_INVALID || aux == gone) return;
  BLEConnection* c = Bluefruit.Connection(aux);
  if (c == nullptr || !c->connected()) return;
  bool sec = c->secured(), promoted = false;
  unsigned long now = millis();
  taskENTER_CRITICAL();
  if (_conn_handle == BLE_CONN_HANDLE_INVALID && _aux_handle == aux) {
    promoted = true;
    _conn_handle = aux;
    _aux_handle = BLE_CONN_HANDLE_INVALID;
    _conn_started = now;
    _secured_at = now;
    _got_frame = false;
    _secure_kick = false;
    _isDeviceConnected = sec;
  }
  taskEXIT_CRITICAL();
  if (!promoted) return;   // a new link took the place meanwhile
  BLE_DEBUG_PRINTLN("SerialBLEInterface: second link 0x%04X is now the first (secured=%d)", aux, (int)sec);
  if (sec) requestConnParams(aux);
#endif
}

// loop(): the first link is gone and no event said so. False when the event came after all, and maybe a new link with
// it: then nothing of that one is touched
bool SerialBLEInterface::forgetLink(uint16_t handle) {
  taskENTER_CRITICAL();
  bool ours = _conn_handle == handle;
  if (ours) {
    _conn_handle = BLE_CONN_HANDLE_INVALID;
    _isDeviceConnected = false;
    _secure_kick = false;
    requestFlush();   // here: a link that comes right after must not lose its first frames
  }
  taskEXIT_CRITICAL();
  if (ours) promoteAux(handle);   // as the disconnect callback would have
  return ours;
}

void SerialBLEInterface::onDisconnect(uint16_t connection_handle, uint8_t reason) {
  BLE_DEBUG_PRINTLN("SerialBLEInterface: disconnected handle=0x%04X reason=%u", connection_handle, reason);
  if (instance) {
    if (instance->_aux_handle == connection_handle) {
      instance->_aux_handle = BLE_CONN_HANDLE_INVALID;
      instance->_aux_kick = false;
    }
    if (instance->_conn_handle == connection_handle) {
      instance->_conn_handle = BLE_CONN_HANDLE_INVALID;
      instance->_isDeviceConnected = false;
      instance->_secure_kick = false;
      instance->requestFlush();
      instance->promoteAux(connection_handle);
    }
    instance->advertiseIfRoom();
  }
}

void SerialBLEInterface::onSecured(uint16_t connection_handle) {
  BLE_DEBUG_PRINTLN("SerialBLEInterface: onSecured handle=0x%04X", connection_handle);
  if (instance) {
    // Bluefruit calls this for every CONN_SEC_UPDATE, even when the link stayed open (mode 1 level 1)
    BLEConnection* conn = Bluefruit.Connection(connection_handle);
    if (conn == nullptr || !conn->secured()) {
      BLE_DEBUG_PRINTLN("onSecured: handle=0x%04X not encrypted, ignoring", connection_handle);
      return;
    }
    if (instance->isValidConnection(connection_handle, true)) {
      instance->_secured_at = millis();
      instance->_got_frame = false;
      instance->_isDeviceConnected = true;
      
      // Apple: "The product will not read or use the parameters in the Peripheral Preferred Connection Parameters characteristic."
      // So we explicitly set it here to make Android & Apple match
      requestConnParams(connection_handle);
    } else {
      BLE_DEBUG_PRINTLN("onSecured: ignoring stale/duplicate callback");
    }
  }
}

bool SerialBLEInterface::onPairingPasskey(uint16_t connection_handle, uint8_t const passkey[6], bool match_request) {
  (void)passkey;
  BLE_DEBUG_PRINTLN("SerialBLEInterface: pairing passkey request match=%d", match_request);
  if (instance) {
    instance->setPairing(connection_handle, true);   // give the user time to type the PIN
    if (instance->_conn_handle == connection_handle) instance->_conn_started = millis();  // from now on
    if (instance->_aux_handle == connection_handle) instance->_aux_active = millis();
  }
  return true;
}

void SerialBLEInterface::onPairingComplete(uint16_t connection_handle, uint8_t auth_status) {
  BLE_DEBUG_PRINTLN("SerialBLEInterface: pairing complete handle=0x%04X status=%u", connection_handle, auth_status);
  if (instance) {
    if (instance->isValidConnection(connection_handle)) {
      if (auth_status == BLE_GAP_SEC_STATUS_SUCCESS) {
        BLE_DEBUG_PRINTLN("SerialBLEInterface: pairing successful");
      } else {
        BLE_DEBUG_PRINTLN("SerialBLEInterface: pairing failed, disconnecting");
        instance->disconnect();
      }
    } else if (auth_status != BLE_GAP_SEC_STATUS_SUCCESS && instance->_aux_handle == connection_handle) {
      sd_ble_gap_disconnect(connection_handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);
    } else {
      BLE_DEBUG_PRINTLN("onPairingComplete: ignoring stale callback");
    }
  }
}

void SerialBLEInterface::onBLEEvent(ble_evt_t* evt) {
  if (!instance) return;

  // This runs synchronously in the BLE task, before the queued onConnect() callback, so it keys
  // on the handle and is not reset by onConnect().
  if (evt->header.evt_id == BLE_GAP_EVT_CONNECTED) {
    instance->setPairing(evt->evt.gap_evt.conn_handle, false);   // a new link starts afresh
  } else if (evt->header.evt_id == BLE_GAP_EVT_SEC_PARAMS_REQUEST || evt->header.evt_id == BLE_GAP_EVT_PASSKEY_DISPLAY) {
    // pairing has started: the PIN may still have to be typed on the phone
    instance->setPairing(evt->evt.gap_evt.conn_handle, true);
  }

  if (evt->header.evt_id == BLE_GAP_EVT_CONN_PARAM_UPDATE_REQUEST) {
    uint16_t conn_handle = evt->evt.gap_evt.conn_handle;
    if (instance->isValidConnection(conn_handle)) {
      BLE_DEBUG_PRINTLN("CONN_PARAM_UPDATE_REQUEST: handle=0x%04X, min_interval=%u, max_interval=%u, latency=%u, timeout=%u",
                       conn_handle,
                       evt->evt.gap_evt.params.conn_param_update_request.conn_params.min_conn_interval,
                       evt->evt.gap_evt.params.conn_param_update_request.conn_params.max_conn_interval,
                       evt->evt.gap_evt.params.conn_param_update_request.conn_params.slave_latency,
                       evt->evt.gap_evt.params.conn_param_update_request.conn_params.conn_sup_timeout);
      
      uint32_t err_code = sd_ble_gap_conn_param_update(conn_handle, NULL);
      if (err_code == NRF_SUCCESS) {
        BLE_DEBUG_PRINTLN("Accepted CONN_PARAM_UPDATE_REQUEST (using PPCP)");
      } else {
        BLE_DEBUG_PRINTLN("ERROR: Failed to accept CONN_PARAM_UPDATE_REQUEST: 0x%08X", err_code);
      }
    } else {
      BLE_DEBUG_PRINTLN("CONN_PARAM_UPDATE_REQUEST: ignoring stale callback for handle=0x%04X", conn_handle);
    }
  }
}

void SerialBLEInterface::begin(const char* prefix, char* name, uint32_t pin_code) {
  instance = this;

  char charpin[20];
  snprintf(charpin, sizeof(charpin), "%06lu", (unsigned long)(pin_code % 1000000));   // Bluefruit wants exactly 6 digits
  
  #ifdef DISABLE_BLE_LED  // use variant platformio.ini build_flags macro: -D DISABLE_BLE_LED
    Bluefruit.autoConnLed(false);  // false removes the automatic control of the LED by the Bluefruit library
  #else
    Bluefruit.autoConnLed(true);  // true leaves the default automatic control of the LED by the Bluefruit library
  #endif
  
  Bluefruit.configPrphBandwidth(BANDWIDTH_MAX);
#ifdef NO_PHONE_LOCATION
  _max_links = 1;   // the second link is only for the location app
#else
  _max_links = BLE_MAX_LINKS > 1 ? 2 : 1;
#endif
  if (!Bluefruit.begin(_max_links, 0) && _max_links > 1) {
    // the SoftDevice RAM (fixed by the linker script) does not fit two links: the old single link
    BLE_DEBUG_PRINTLN("SerialBLEInterface: 2 links do not fit, using 1");
    sd_softdevice_disable();
    _max_links = 1;
    Bluefruit.begin(1, 0);
  }
 
  char dev_name[32+16];
  if (strcmp(name, "@@MAC") == 0) {
    ble_gap_addr_t addr;
    if (sd_ble_gap_addr_get(&addr) == NRF_SUCCESS) {
      sprintf(name, "%02X%02X%02X%02X%02X%02X",    // modify (IN-OUT param)
          addr.addr[5], addr.addr[4], addr.addr[3], addr.addr[2], addr.addr[1], addr.addr[0]);
    }
  }
  sprintf(dev_name, "%s%s", prefix, name);

  // Connection interval units: 1.25ms, supervision timeout units: 10ms
  ble_gap_conn_params_t ppcp_params;
  ppcp_params.min_conn_interval = BLE_MIN_CONN_INTERVAL;
  ppcp_params.max_conn_interval = BLE_MAX_CONN_INTERVAL;
  ppcp_params.slave_latency = BLE_SLAVE_LATENCY;
  ppcp_params.conn_sup_timeout = BLE_CONN_SUP_TIMEOUT;
  
  uint32_t err_code = sd_ble_gap_ppcp_set(&ppcp_params);
  if (err_code == NRF_SUCCESS) {
    BLE_DEBUG_PRINTLN("PPCP set: %u-%ums interval, latency=%u, %ums timeout",
                     ppcp_params.min_conn_interval * 5 / 4,  // convert to ms (1.25ms units)
                     ppcp_params.max_conn_interval * 5 / 4,
                     ppcp_params.slave_latency,
                     ppcp_params.conn_sup_timeout * 10);  // convert to ms (10ms units)
  } else {
    BLE_DEBUG_PRINTLN("Failed to set PPCP: %lu", err_code);
  }
  
  Bluefruit.setTxPower(BLE_TX_POWER);
  Bluefruit.setName(dev_name);

  Bluefruit.Security.setMITM(true);
  Bluefruit.Security.setPIN(charpin);
  Bluefruit.Security.setIOCaps(true, false, false);
  Bluefruit.Security.setPairPasskeyCallback(onPairingPasskey);
  Bluefruit.Security.setPairCompleteCallback(onPairingComplete);

  Bluefruit.Periph.setConnectCallback(onConnect);
  Bluefruit.Periph.setDisconnectCallback(onDisconnect);
  Bluefruit.Security.setSecuredCallback(onSecured);

  Bluefruit.setEventCallback(onBLEEvent);

  bleuart.setPermission(SECMODE_ENC_WITH_MITM, SECMODE_ENC_WITH_MITM);
  bleuart.begin();
  bleuart.setRxCallback(onBleUartRX);

  // phone location: a characteristic of its own, so our app can write it next to (or over the same
  // link as) the messaging app without a frame in its UART stream
#ifndef NO_PHONE_LOCATION
  locsvc.setUuid(BLEUuid(PHONE_LOC_SERVICE_UUID));
  locsvc.begin();
  locchr.setUuid(BLEUuid(PHONE_LOC_CHAR_UUID));
  locchr.setProperties(CHR_PROPS_READ | CHR_PROPS_WRITE);
  locchr.setPermission(SECMODE_ENC_WITH_MITM, SECMODE_ENC_WITH_MITM);
  locchr.setMaxLen(PHONE_LOC_WRITE_LEN + 1);
  locchr.setWriteCallback(onLocWrite);
  locchr.begin();
  locchr.write(_loc_status, sizeof(_loc_status));
#endif



  // Register DFU on the main BLE stack so paired clients can discover it
  // without switching the device into a separate OTA-only BLE mode first.
  bledfu.setPermission(SECMODE_ENC_WITH_MITM, SECMODE_ENC_WITH_MITM);
  bledfu.begin();

  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addService(bleuart);

  Bluefruit.ScanResponse.addName();

  Bluefruit.Advertising.setInterval(BLE_ADV_INTERVAL_MIN, BLE_ADV_INTERVAL_MAX);
  Bluefruit.Advertising.setFastTimeout(BLE_ADV_FAST_TIMEOUT);

  Bluefruit.Advertising.restartOnDisconnect(true);

}

// loop() context only
void SerialBLEInterface::clearBuffers() {
  _flush_req = false;
  send_queue_len = 0;
  // consumer side: drop what was queued before the request, never step back over consumed frames
  uint8_t head = recv_head, upto = _flush_upto, tail = recv_tail;
  if ((upto - head + FRAME_QUEUE_SIZE) % FRAME_QUEUE_SIZE <= (tail - head + FRAME_QUEUE_SIZE) % FRAME_QUEUE_SIZE) {
    recv_head = upto;
  }
  _last_retry_attempt = 0;
  bleuart.flush();
}

void SerialBLEInterface::shiftSendQueueLeft() {
  if (send_queue_len > 0) {
    send_queue_len--;
    for (uint8_t i = 0; i < send_queue_len; i++) {
      send_queue[i] = send_queue[i + 1];
    }
  }
}


bool SerialBLEInterface::isValidConnection(uint16_t handle, bool requireWaitingForSecurity) const {
  if (_conn_handle != handle) {
    return false;
  }
  BLEConnection* conn = Bluefruit.Connection(handle);
  if (conn == nullptr || !conn->connected()) {
    return false;
  }
  if (requireWaitingForSecurity && _isDeviceConnected) {
    return false;
  }
  return true;
}

bool SerialBLEInterface::isAdvertising() const {
  ble_gap_addr_t adv_addr;
  uint32_t err_code = sd_ble_gap_adv_addr_get(0, &adv_addr);
  return (err_code == NRF_SUCCESS);
}

void SerialBLEInterface::enable() {
  if (_isEnabled) return;

  _isEnabled = true;
  clearBuffers();
  _last_health_check = millis();

  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(BLE_ADV_INTERVAL_MIN, BLE_ADV_INTERVAL_MAX);   // a disable() with a link up left the slow one
  Bluefruit.Advertising.start(0);
}

void SerialBLEInterface::disconnect() {
  if (_conn_handle != BLE_CONN_HANDLE_INVALID) {
    sd_ble_gap_disconnect(_conn_handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);
  }
}

void SerialBLEInterface::disable() {
  _isEnabled = false;
  BLE_DEBUG_PRINTLN("SerialBLEInterface: disable");

  Bluefruit.Advertising.restartOnDisconnect(false);
  Bluefruit.Advertising.stop();
  disconnect();
  if (_aux_handle != BLE_CONN_HANDLE_INVALID) sd_ble_gap_disconnect(_aux_handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);
  _last_health_check = 0;
}

size_t SerialBLEInterface::writeFrame(const uint8_t src[], size_t len) {
  if (len > MAX_FRAME_SIZE) {
    BLE_DEBUG_PRINTLN("writeFrame(), frame too big, len=%u", (unsigned)len);
    return 0;
  }

  bool connected = isConnected();
  if (connected && len > 0) {
    if (send_queue_len >= FRAME_QUEUE_SIZE) {
      BLE_DEBUG_PRINTLN("writeFrame(), send_queue is full!");
      return 0;
    }

    send_queue[send_queue_len].len = len;
    memcpy(send_queue[send_queue_len].buf, src, len);
    send_queue_len++;
    
    return len;
  }
  return 0;
}

size_t SerialBLEInterface::checkRecvFrame(uint8_t dest[]) {
  if (_flush_req) {
    clearBuffers();
  }

  if (send_queue_len > 0) {
    if (!isConnected()) {
      BLE_DEBUG_PRINTLN("writeBytes: connection invalid, clearing send queue");
      send_queue_len = 0;
    } else {
      unsigned long now = millis();
      bool throttle_active = (_last_retry_attempt > 0 && (now - _last_retry_attempt) < BLE_RETRY_THROTTLE_MS);

      if (!throttle_active) {
        Frame frame_to_send = send_queue[0];

        // to the first link by handle: bleuart.write(buf, len) goes to the last connected one
        size_t written = bleuart.write(_conn_handle, frame_to_send.buf, frame_to_send.len);
        if (written == frame_to_send.len) {
          BLE_DEBUG_PRINTLN("writeBytes: sz=%u, hdr=%u", (unsigned)frame_to_send.len, (unsigned)frame_to_send.buf[0]);
          _last_retry_attempt = 0;
          shiftSendQueueLeft();
        } else if (written > 0) {
          BLE_DEBUG_PRINTLN("writeBytes: partial write, sent=%u of %u, dropping corrupted frame", (unsigned)written, (unsigned)frame_to_send.len);
          _last_retry_attempt = 0;
          shiftSendQueueLeft();
        } else {
          if (!isConnected()) {
            BLE_DEBUG_PRINTLN("writeBytes failed: connection lost, dropping frame");
            _last_retry_attempt = 0;
            shiftSendQueueLeft();
          } else {
            BLE_DEBUG_PRINTLN("writeBytes failed (buffer full), keeping frame for retry");
            _last_retry_attempt = now;
          }
        }
      }
    }
  }
  
  uint8_t head = recv_head;
  if (head != recv_tail) {
    size_t len = recv_queue[head].len;
    memcpy(dest, recv_queue[head].buf, len);
    
    BLE_DEBUG_PRINTLN("readBytes: sz=%u, hdr=%u", (unsigned)len, (unsigned)dest[0]);
    
    __DMB();   // finish reading the slot before handing it back to the producer
    recv_head = (head + 1) % FRAME_QUEUE_SIZE;
    return len;
  }
  
  checkStaleConnection(millis());   // its own millis() after reading the handle (see there)
  checkAuxConnection();
  unsigned long now = millis();

  // Advertising watchdog: periodically check if advertising is running, restart if not
  // Only run when truly disconnected (no connection handle), not during connection establishment
  if (_isEnabled && !isConnected() && _conn_handle == BLE_CONN_HANDLE_INVALID) {
    if (now - _last_health_check >= BLE_HEALTH_CHECK_INTERVAL) {
      _last_health_check = now;
      
      if (!isAdvertising()) {
        BLE_DEBUG_PRINTLN("SerialBLEInterface: advertising watchdog - advertising stopped, restarting");
        Bluefruit.Advertising.start(0);
      }
    }
  } else if (_isEnabled && _max_links > 1 && now - _last_health_check >= BLE_HEALTH_CHECK_INTERVAL) {
    _last_health_check = now;
    advertiseIfRoom();   // one link up: keep the slow advertising for the second
  }
  
  return 0;
}

// time since `at`; 0 when a BLE callback stamped `at` after `now` was read (it runs in another task)
static unsigned long elapsed(unsigned long now, unsigned long at) {
  return (long)(now - at) < 0 ? 0 : now - at;
}

// loop() context only
void SerialBLEInterface::checkStaleConnection(unsigned long) {
  uint16_t handle = _conn_handle;
  if (handle == BLE_CONN_HANDLE_INVALID) return;
  // the time only now: a connect callback that ran since (it sets _conn_started) must not look 49 days old
  unsigned long now = millis();

  // the link is gone but the disconnect callback was missed: forget it, so the advertising
  // watchdog below runs again instead of waiting for a connection that does not exist
  BLEConnection* conn = Bluefruit.Connection(handle);
  if (conn == nullptr || !conn->connected()) {
    if (elapsed(now, _conn_started) >= BLE_HEALTH_CHECK_INTERVAL) {
      BLE_DEBUG_PRINTLN("SerialBLEInterface: handle=0x%04X no longer connected, clearing", handle);
      if (forgetLink(handle)) _last_health_check = 0;   // check advertising at once
    }
    return;
  }

  bool stale;
  unsigned long age = elapsed(now, _conn_started);
  if (_isDeviceConnected) {
    if (_got_frame) return;   // an app is talking to us, all good
    stale = elapsed(now, _secured_at) >= BLE_IDLE_SECURED_TIMEOUT_MS;
  } else {
    stale = age >= (isPairing(handle) ? BLE_PAIRING_TIMEOUT_MS : BLE_SECURE_TIMEOUT_MS);
  }
  if (!_secure_kick && stale) {
    BLE_DEBUG_PRINTLN("SerialBLEInterface: handle=0x%04X idle (secured=%d) after %lu ms, disconnecting",
                      handle, (int)_isDeviceConnected, age);
    bool ok = sd_ble_gap_disconnect(handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION) == NRF_SUCCESS;
    taskENTER_CRITICAL();
    if (_conn_handle == handle) {   // not replaced by a new connection meanwhile
      _secure_kick = true;
      // wait up to 10 s for the disconnect event; when the request was refused it is repeated below
      _conn_started = now;
      _kick_failed = !ok;
      _kick_retry_at = now;
    }
    taskEXIT_CRITICAL();
  } else if (_secure_kick && _kick_failed && age < BLE_HEALTH_CHECK_INTERVAL) {
    // the SoftDevice refused the request: ask again every second, for up to 10 s from the first try
    if (now - _kick_retry_at >= 1000) {
      bool ok = sd_ble_gap_disconnect(handle, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION) == NRF_SUCCESS;
      taskENTER_CRITICAL();
      if (_conn_handle == handle) {
        _kick_retry_at = now;
        if (ok) _kick_failed = false;   // sent: now only the event is awaited (until the 10 s are over)
      }
      taskEXIT_CRITICAL();
    }
  } else if (_secure_kick && age >= BLE_HEALTH_CHECK_INTERVAL) {
    // the disconnect did not complete (no event in 10 s): give up on this handle
    BLE_DEBUG_PRINTLN("SerialBLEInterface: handle=0x%04X disconnect did not complete, clearing", handle);
    if (forgetLink(handle)) _last_health_check = 0;
  }
}

void SerialBLEInterface::onBleUartRX(uint16_t conn_handle) {
  if (!instance) {
    return;
  }
  
#ifndef NO_PHONE_LOCATION
  if (conn_handle != instance->_conn_handle && conn_handle == instance->_aux_handle && !instance->_got_frame) {
    // the second link talks UART and the first never did (a phone's idle background reconnect, or
    // our location app): the one that talks is the messaging app, so the two swap
    BLEConnection* c = Bluefruit.Connection(conn_handle);
    if (c != nullptr && c->connected() && c->secured()) {
      unsigned long now = millis();
      taskENTER_CRITICAL();
      uint16_t old = instance->_conn_handle;
      instance->_conn_handle = conn_handle;
      instance->_aux_handle = linkUp(old) ? old : BLE_CONN_HANDLE_INVALID;
      instance->_aux_active = now;
      instance->_aux_kick = false;
      instance->_conn_started = now;
      instance->_secured_at = now;
      instance->_isDeviceConnected = true;
      instance->_secure_kick = false;
      instance->_kick_failed = false;
      taskEXIT_CRITICAL();
      instance->requestFlush();   // replies queued for the old link; this frame comes after the mark
      requestConnParams(conn_handle);
      BLE_DEBUG_PRINTLN("SerialBLEInterface: link 0x%04X talks, swapped with 0x%04X", conn_handle, old);
    }
  }
#endif

  if (instance->_conn_handle != conn_handle || !instance->isConnected()) {
    while (instance->bleuart.available() > 0) {
      instance->bleuart.read();
    }
    return;
  }
  
  while (instance->bleuart.available() > 0) {
    uint8_t tail = instance->recv_tail;
    uint8_t next = (tail + 1) % FRAME_QUEUE_SIZE;
    if (next == instance->recv_head) {   // ring full
      while (instance->bleuart.available() > 0) {
        instance->bleuart.read();
      }
      BLE_DEBUG_PRINTLN("onBleUartRX: recv queue full, dropping data");
      break;
    }
    
    int avail = instance->bleuart.available();
    
    if (avail > MAX_FRAME_SIZE) {
      BLE_DEBUG_PRINTLN("onBleUartRX: WARN: BLE RX overflow, avail=%d, draining all", avail);
      uint8_t drain_buf[BLE_RX_DRAIN_BUF_SIZE];
      while (instance->bleuart.available() > 0) {
        int chunk = instance->bleuart.available() > BLE_RX_DRAIN_BUF_SIZE ? BLE_RX_DRAIN_BUF_SIZE : instance->bleuart.available();
        instance->bleuart.readBytes(drain_buf, chunk);
      }
      continue;
    }
    
    int read_len = avail;
    instance->recv_queue[tail].len = read_len;
    instance->bleuart.readBytes(instance->recv_queue[tail].buf, read_len);
    __DMB();   // publish the slot contents before the new tail
    instance->recv_tail = next;
    instance->_got_frame = true;
  }
}

bool SerialBLEInterface::isConnected() const {
  return _isDeviceConnected && Bluefruit.connected() > 0;
}

bool SerialBLEInterface::isWriteBusy() const {
  return send_queue_len >= (FRAME_QUEUE_SIZE * 2 / 3);
}

// loop() context only: the second link may stay as long as it is busy with the location
void SerialBLEInterface::checkAuxConnection() {
#ifndef NO_PHONE_LOCATION
  uint16_t h = _aux_handle;
  if (h == BLE_CONN_HANDLE_INVALID) return;
  unsigned long now = millis();
  if (!linkUp(h)) {
    if (elapsed(now, _aux_active) >= BLE_HEALTH_CHECK_INTERVAL) {   // missed disconnect event
      taskENTER_CRITICAL();
      if (_aux_handle == h) { _aux_handle = BLE_CONN_HANDLE_INVALID; _aux_kick = false; }
      taskEXIT_CRITICAL();
    }
    return;
  }
  if (_aux_kick) {
    if (now - _aux_kick_at >= BLE_HEALTH_CHECK_INTERVAL) {
      taskENTER_CRITICAL();
      if (_aux_handle == h) { _aux_handle = BLE_CONN_HANDLE_INVALID; _aux_kick = false; }
      taskEXIT_CRITICAL();
    } else if (now - _aux_retry_at >= 1000) {
      _aux_retry_at = now;
      sd_ble_gap_disconnect(h, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);   // refused or lost: again
    }
    return;
  }
  unsigned long lim = isPairing(h) ? BLE_PAIRING_TIMEOUT_MS : BLE_AUX_IDLE_MS;
  if (elapsed(now, _aux_active) >= lim) {
    BLE_DEBUG_PRINTLN("SerialBLEInterface: second link 0x%04X idle, disconnecting", h);
    sd_ble_gap_disconnect(h, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);
    taskENTER_CRITICAL();
    if (_aux_handle == h) {   // not replaced by a new link meanwhile: that one must not be thrown out
      _aux_kick = true;
      _aux_kick_at = _aux_retry_at = now;
    }
    taskEXIT_CRITICAL();
  }
#endif
}

// BLE callback task (any link; the characteristic itself needs an encrypted, MITM link)
void SerialBLEInterface::onLocWrite(uint16_t conn_handle, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
#ifdef NO_PHONE_LOCATION
  (void)conn_handle; (void)chr; (void)data; (void)len;
#else
  (void)chr;
  if (!instance || data == nullptr || len == 0) return;
  if (len > PHONE_LOC_WRITE_LEN) len = PHONE_LOC_WRITE_LEN;
  instance->_loc_seq++;            // odd: being written
  __DMB();
  memcpy(instance->_loc_buf, data, len);
  instance->_loc_len = len;
  __DMB();
  instance->_loc_seq++;            // even: complete
  if (conn_handle == instance->_aux_handle) instance->_aux_active = millis();
  // the SoftDevice keeps the written bytes as the value: a read before loop() handled it must still get
  // the state (the app tells the two apart by the write count in [4])
  instance->publishLocStatus();
#endif
}

#ifndef NO_PHONE_LOCATION
size_t SerialBLEInterface::takePhoneLocation(uint8_t dest[], size_t max) {
  uint32_t s1 = _loc_seq;
  if (s1 == _loc_taken || (s1 & 1)) return 0;
  __DMB();
  size_t n = _loc_len;
  if (n > max) n = max;
  memcpy(dest, _loc_buf, n);
  __DMB();
  if (_loc_seq != s1) return 0;    // written again meanwhile: next loop
  _loc_taken = s1;
  return n;
}

void SerialBLEInterface::setPhoneLocationStatus(const uint8_t src[], size_t len) {
  if (len > sizeof(_loc_status)) len = sizeof(_loc_status);
  taskENTER_CRITICAL();   // the BLE task copies it out in onLocWrite: never half old, half new
  memcpy(_loc_status, src, len);
  _loc_ver++;
  taskEXIT_CRITICAL();
  publishLocStatus();
}

// The BLE task (after a write) and loop() both put the state into the characteristic. The one that copied it before a
// change and writes it after would leave the old one there: it looks again and repeats.
void SerialBLEInterface::publishLocStatus() {
  uint8_t st[PHONE_LOC_STATUS_LEN];
  uint32_t ver;
  do {
    taskENTER_CRITICAL();
    memcpy(st, _loc_status, sizeof(st));
    ver = _loc_ver;
    taskEXIT_CRITICAL();
    locchr.write(st, sizeof(st));
  } while (ver != _loc_ver);
}
#endif
