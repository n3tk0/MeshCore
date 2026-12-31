#include "SerialBLEInterface.h"
#include "esp_mac.h"
#if !defined(CONFIG_NIMBLE_ENABLED)
#include "esp_bt.h"
#include "esp_bt_main.h"
#endif

// See the following for generating UUIDs:
// https://www.uuidgenerator.net/

#define SERVICE_UUID           "6E400001-B5A3-F393-E0A9-E50E24DCCA9E" // UART service UUID
#define CHARACTERISTIC_UUID_RX "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_TX "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

#define ADVERT_RESTART_DELAY  1000   // millis
#define ADVERT_STOP_DELAY      100   // millis from stop() to start(): the stack only queues them
#define ADVERT_FAST_MILLIS   60000   // with setCalmAdvertising(): how long it stays fast
#define ADVERT_FAST_MIN  0x20        // 20 ms, 40 ms: what the library uses (units of 0.625 ms)
#define ADVERT_FAST_MAX  0x40
#define ADVERT_CALM      874         // 546.25 ms, one of the intervals Apple recommends

void SerialBLEInterface::begin(const char* prefix, char* name, uint32_t pin_code) {
  _pin_code = pin_code;

  if (strcmp(name, "@@MAC") == 0) {
    uint8_t addr[8];
    memset(addr, 0, sizeof(addr));
    esp_efuse_mac_get_default(addr);
    sprintf(name, "%02X%02X%02X%02X%02X%02X",    // modify (IN-OUT param)
          addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
  }
  snprintf(_dev_name, sizeof(_dev_name), "%s%s", prefix, name);
  build();
}

bool SerialBLEInterface::build() {
  // Create the BLE Device
#if defined(CONFIG_NIMBLE_ENABLED)
  if (!BLEDevice::init(_dev_name)) return false;   // NimBLE: false when the host or the link to the radio chip does not start
#else
  BLEDevice::init(_dev_name);
#endif
  BLEDevice::setSecurityCallbacks(this);
  BLEDevice::setMTU(MAX_FRAME_SIZE + 3);   // a notification or a write carries MTU - 3 bytes

#if defined(CONFIG_NIMBLE_ENABLED)
  BLESecurity::setPassKey(true, _pin_code);
  BLESecurity::setCapability(ESP_IO_CAP_OUT);
  BLESecurity::setAuthenticationMode(true, true, true);   // bonding, MITM, secure connections
  BLESecurity::setInitEncryptionKey(); BLESecurity::setRespEncryptionKey();   // ENC and ID keys both ways: phones with random addresses come back
  BLESecurity::resetSecurity();   // a connection cut by powerDown() did not get to reset it
#else
  BLESecurity  sec;
  sec.setStaticPIN(_pin_code);
  sec.setAuthenticationMode(ESP_LE_AUTH_REQ_SC_MITM_BOND);
#endif

  //BLEDevice::setPower(ESP_PWR_LVL_N8);

  // powerUp() may run in a task of its own while loop() goes on: the members are set only when all of it is ready,
  // pServer last, because everybody looks at that one first
  // Create the BLE Server
  BLEServer* server = BLEDevice::createServer();
#if defined(CONFIG_NIMBLE_ENABLED)
  if (server == NULL) { BLEDevice::deinit(false); return false; }
#else
  if (server == NULL) return false;
#endif
  server->setCallbacks(this);

  // Create the BLE Service
  BLEService* service = server->createService(SERVICE_UUID);

  // Create a BLE Characteristic
#if defined(CONFIG_NIMBLE_ENABLED)
  // NimBLE takes the rights from the properties (setAccessPermissions() does nothing there): encrypted and paired with
  // the PIN, or the stack answers with an error. It makes the 0x2902 descriptor itself.
  BLECharacteristic* tx = service->createCharacteristic(CHARACTERISTIC_UUID_TX, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
                                                        | BLECharacteristic::PROPERTY_READ_ENC | BLECharacteristic::PROPERTY_READ_AUTHEN);
  BLE2902* notify = NULL;
  BLECharacteristic* rx = service->createCharacteristic(CHARACTERISTIC_UUID_RX, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR   // NR: see below
                                                        | BLECharacteristic::PROPERTY_WRITE_ENC | BLECharacteristic::PROPERTY_WRITE_AUTHEN);
  rx->setCallbacks(this);
#ifndef NO_PHONE_LOCATION
  BLECharacteristic* loc = service->createCharacteristic(PHONE_LOC_CHAR_UUID, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE
                                                         | BLECharacteristic::PROPERTY_READ_ENC | BLECharacteristic::PROPERTY_READ_AUTHEN
                                                         | BLECharacteristic::PROPERTY_WRITE_ENC | BLECharacteristic::PROPERTY_WRITE_AUTHEN);
#endif
#else
  BLECharacteristic* tx = service->createCharacteristic(CHARACTERISTIC_UUID_TX, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  tx->setAccessPermissions(ESP_GATT_PERM_READ_ENC_MITM);
  BLE2902* notify = new BLE2902();
  tx->addDescriptor(notify);

  BLECharacteristic* rx = service->createCharacteristic(CHARACTERISTIC_UUID_RX,
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);   // NR: the app's LoRa OTA pieces, many in a row
  rx->setAccessPermissions(ESP_GATT_PERM_WRITE_ENC_MITM);
  rx->setCallbacks(this);
#ifndef NO_PHONE_LOCATION
  BLECharacteristic* loc = service->createCharacteristic(PHONE_LOC_CHAR_UUID, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE);
  loc->setAccessPermissions(ESP_GATT_PERM_READ_ENC_MITM | ESP_GATT_PERM_WRITE_ENC_MITM);
#endif
#endif
#ifndef NO_PHONE_LOCATION
  // phone location: its own characteristic, so our app can write it over the messaging app's link
  // without a frame in the UART stream
  loc->setCallbacks(this);
  portENTER_CRITICAL(&_loc_mux);
  uint8_t st[PHONE_LOC_STATUS_LEN];
  memcpy(st, _loc_status, sizeof(st));
  portEXIT_CRITICAL(&_loc_mux);
  loc->setValue(st, sizeof(st));
#else
  BLECharacteristic* loc = NULL;
#endif

  if (!_advert_ready) server->getAdvertising()->addServiceUUID(SERVICE_UUID);
  _advert_ready = true;

  pTxCharacteristic = tx;
  pRxCharacteristic = rx;
  pLocCharacteristic = loc;
  pTxNotify = notify;
  pService = service;
  __sync_synchronize();
  pServer = server;
  return true;
}

void SerialBLEInterface::powerDown() {
  if (pServer == NULL) return;
  if (_isEnabled) disable();
  BLEDevice::deinit(false);   // stops the Bluetooth tasks first: from here on nobody calls into the objects below
#if defined(CONFIG_NIMBLE_ENABLED)
  // deinit() deleted the server and the advertising object, nothing else. ~BLEService() is private in this library, so
  // the service (a few bytes) stays; the characteristics go, they are the larger part.
  delete pTxCharacteristic; delete pRxCharacteristic; delete pLocCharacteristic;
  _advert_ready = false;          // the next advertising object is a new one: it needs the service UUID again
  _service_started = false;
  BLESecurity::resetSecurity();
#else
  // the library never frees what it created
  delete pServer; delete pService; delete pTxCharacteristic; delete pRxCharacteristic; delete pLocCharacteristic; delete pTxNotify;
#endif
  pServer = NULL; pService = NULL; pTxCharacteristic = pRxCharacteristic = pLocCharacteristic = NULL; pTxNotify = NULL;
  oldDeviceConnected = deviceConnected = false;
  adv_restart_time = 0;
  _calm_at = 0;
  _restart_calm = false;
  clearBuffers();
}

bool SerialBLEInterface::powerUp() {
  if (pServer != NULL) return true;
#if defined(CONFIG_NIMBLE_ENABLED)
  return build();   // NimBLE: BLEDevice::init() starts the host and the controller (or the link to the radio chip) itself
#else
  // BLEDevice::init() waits for ever when the controller gets no memory, so the parts that can fail come first, here.
  // It then finds them running.
  if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE) {
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3
    if (_modem_sleep) {
      cfg.sleep_mode = ESP_BT_SLEEP_MODE_1;
      cfg.sleep_clock = ESP_BT_SLEEP_CLOCK_MAIN_XTAL;   // no 32 kHz crystal needed
    }
#endif
    if (esp_bt_controller_init(&cfg) != ESP_OK) return false;
  }
#if CONFIG_IDF_TARGET_ESP32
  const esp_bt_mode_t mode = ESP_BT_MODE_BTDM;   // as btStart(): it has to be the mode in the configuration
#else
  const esp_bt_mode_t mode = ESP_BT_MODE_BLE;
#endif
  bool ok = esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED || esp_bt_controller_enable(mode) == ESP_OK;
  if (ok && esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_UNINITIALIZED) ok = esp_bluedroid_init() == ESP_OK;
  if (ok && esp_bluedroid_get_status() != ESP_BLUEDROID_STATUS_ENABLED) ok = esp_bluedroid_enable() == ESP_OK;
  if (!ok) {
    esp_bluedroid_disable();   // those that did not start only return an error
    esp_bluedroid_deinit();
    esp_bt_controller_disable();
    esp_bt_controller_deinit();
    return false;
  }
  return build();
#endif
}

void SerialBLEInterface::startAdvertising(bool fast) {
  if (_calm) {
    pServer->getAdvertising()->setMinInterval(fast ? ADVERT_FAST_MIN : ADVERT_CALM);
    pServer->getAdvertising()->setMaxInterval(fast ? ADVERT_FAST_MAX : ADVERT_CALM);
    _calm_at = fast ? (millis() + ADVERT_FAST_MILLIS) | 1 : 0;
  }
  _restart_calm = false;
  pServer->getAdvertising()->start();
}

void SerialBLEInterface::hurry() {
  if (!_calm || !_isEnabled || pServer == NULL) return;
  _restart_calm = false;   // a restart that is already under way becomes a fast one
  if (adv_restart_time || hasPeer()) return;
  if (_calm_at) { _calm_at = (millis() + ADVERT_FAST_MILLIS) | 1; return; }   // it is fast now
  pServer->getAdvertising()->stop();
  adv_restart_time = (millis() + ADVERT_STOP_DELAY) | 1;   // checkRecvFrame() starts it, fast
}

// -------- BLESecurityCallbacks methods

uint32_t SerialBLEInterface::onPassKeyRequest() {
  BLE_DEBUG_PRINTLN("onPassKeyRequest()");
  return _pin_code;
}

void SerialBLEInterface::onPassKeyNotify(uint32_t pass_key) {
  BLE_DEBUG_PRINTLN("onPassKeyNotify(%u)", pass_key);
}

bool SerialBLEInterface::onConfirmPIN(uint32_t pass_key) {
  BLE_DEBUG_PRINTLN("onConfirmPIN(%u)", pass_key);
  return true;
}

bool SerialBLEInterface::onSecurityRequest() {
  BLE_DEBUG_PRINTLN("onSecurityRequest()");
  return true;  // allow
}

#if defined(CONFIG_NIMBLE_ENABLED)
// The server calls the one with the status, for success and failure alike; the one without it only comes after a success.
void SerialBLEInterface::onAuthenticationComplete(ble_gap_conn_desc* desc) { onAuthenticationComplete(desc, 0); }
void SerialBLEInterface::onAuthenticationComplete(ble_gap_conn_desc* desc, int status) {
  if (status == 0 && desc && desc->sec_state.encrypted && desc->sec_state.authenticated) {
#else
void SerialBLEInterface::onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) {
  if (cmpl.success) {
#endif
    BLE_DEBUG_PRINTLN(" - SecurityCallback - Authentication Success");
    deviceConnected = true;
  } else {
    BLE_DEBUG_PRINTLN(" - SecurityCallback - Authentication Failure*");

    //pServer->removePeerDevice(pServer->getConnId(), true);
#if defined(CONFIG_NIMBLE_ENABLED)
    if (pServer) pServer->disconnect(desc ? desc->conn_handle : pServer->getConnId());
#else
    pServer->disconnect(pServer->getConnId());
#endif
    if (_isEnabled) adv_restart_time = (millis() + ADVERT_RESTART_DELAY) | 1;   // not while BLE is switched off
  }
}

// -------- BLEServerCallbacks methods

void SerialBLEInterface::onConnect(BLEServer* pServer) {
}

#if defined(CONFIG_NIMBLE_ENABLED)
void SerialBLEInterface::onConnect(BLEServer* pServer, ble_gap_conn_desc* desc) {
  BLE_DEBUG_PRINTLN("onConnect(), conn_handle=%d", desc->conn_handle);
  last_conn_id = desc->conn_handle;
}

void SerialBLEInterface::onMtuChanged(BLEServer* pServer, ble_gap_conn_desc* desc, uint16_t mtu) {
  BLE_DEBUG_PRINTLN("onMtuChanged(), mtu=%d", mtu);
}
#else
void SerialBLEInterface::onConnect(BLEServer* pServer, esp_ble_gatts_cb_param_t *param) {
  BLE_DEBUG_PRINTLN("onConnect(), conn_id=%d, mtu=%d", param->connect.conn_id, pServer->getPeerMTU(param->connect.conn_id));
  last_conn_id = param->connect.conn_id;
}

void SerialBLEInterface::onMtuChanged(BLEServer* pServer, esp_ble_gatts_cb_param_t* param) {
  BLE_DEBUG_PRINTLN("onMtuChanged(), mtu=%d", pServer->getPeerMTU(param->mtu.conn_id));
}
#endif

void SerialBLEInterface::onDisconnect(BLEServer* pServer) {
  BLE_DEBUG_PRINTLN("onDisconnect()");
  deviceConnected = false;
  if (_isEnabled) {
    adv_restart_time = (millis() + ADVERT_RESTART_DELAY) | 1;
  }
}

// -------- BLECharacteristicCallbacks methods

#if defined(CONFIG_NIMBLE_ENABLED)
void SerialBLEInterface::onWrite(BLECharacteristic* pCharacteristic, ble_gap_conn_desc* desc) {
#else
void SerialBLEInterface::onWrite(BLECharacteristic* pCharacteristic, esp_ble_gatts_cb_param_t* param) {
#endif
  uint8_t* rxValue = pCharacteristic->getData();
  int len = pCharacteristic->getLength();

#ifndef NO_PHONE_LOCATION
  if (pCharacteristic != NULL && pCharacteristic == pLocCharacteristic) {
    if (len <= 0) return;
    if (len > PHONE_LOC_WRITE_LEN) len = PHONE_LOC_WRITE_LEN;
    portENTER_CRITICAL(&_loc_mux);
    memcpy(_loc_buf, rxValue, len);
    _loc_len = len;
    _loc_new = true;
    portEXIT_CRITICAL(&_loc_mux);
    publishLocStatus();   // a read gives the state (the write count tells it is old), not the write
    return;
  }
#endif

  if (len > MAX_FRAME_SIZE) {
    BLE_DEBUG_PRINTLN("ERROR: onWrite(), frame too big, len=%d", len);
  } else {
    Frame frame = {};
    frame.len = len;
    memcpy(frame.buf, rxValue, len);

    if (xQueueSend(recv_queue, &frame, 0) != pdTRUE) {
      BLE_DEBUG_PRINTLN("ERROR: onWrite(), recv_queue is full!");
    }
  }
}

// ---------- public methods

void SerialBLEInterface::clearBuffers() {
  xQueueReset(recv_queue);
  send_queue_len = 0;
}

void SerialBLEInterface::enable() { 
  if (_isEnabled || pServer == NULL) return;   // after a powerDown() powerUp() comes first

  _isEnabled = true;
  clearBuffers();

  // Start the service; NimBLE's stop() does nothing, and a second start() would add the service to the running GATT server again
#if defined(CONFIG_NIMBLE_ENABLED)
  if (!_service_started) { pService->start(); _service_started = true; }
#else
  pService->start();
#endif

  // Start advertising

  startAdvertising(true);
  adv_restart_time = 0;
}

void SerialBLEInterface::disable() {
  _isEnabled = false;
  if (pServer == NULL) return;   // powered down

  BLE_DEBUG_PRINTLN("SerialBLEInterface::disable");

  pServer->getAdvertising()->stop();
  pServer->disconnect(last_conn_id);
  pService->stop();
  oldDeviceConnected = deviceConnected = false;
  adv_restart_time = 0;
  _calm_at = 0;
  _restart_calm = false;
}

size_t SerialBLEInterface::writeFrame(const uint8_t src[], size_t len) {
  if (len > MAX_FRAME_SIZE) {
    BLE_DEBUG_PRINTLN("writeFrame(), frame too big, len=%d", len);
    return 0;
  }

  if (deviceConnected && len > 0) {
    if (send_queue_len >= FRAME_QUEUE_SIZE) {
      BLE_DEBUG_PRINTLN("writeFrame(), send_queue is full!");
      return 0;
    }

    send_queue[send_queue_len].len = len;  // add to send queue
    memcpy(send_queue[send_queue_len].buf, src, len);
    send_queue_len++;

    return len;
  }
  return 0;
}

#define  BLE_WRITE_MIN_INTERVAL   60

bool SerialBLEInterface::isWriteBusy() const {
  return (unsigned long)(millis() - _last_write) < BLE_WRITE_MIN_INTERVAL;   // still too soon (wrap-safe)?
}

size_t SerialBLEInterface::checkRecvFrame(uint8_t dest[]) {
  if (send_queue_len > 0   // first, check send queue
    && (unsigned long)(millis() - _last_write) >= BLE_WRITE_MIN_INTERVAL    // space the writes apart (wrap-safe)
  ) {
    _last_write = millis();
    pTxCharacteristic->setValue(send_queue[0].buf, send_queue[0].len);
    pTxCharacteristic->notify();

    BLE_DEBUG_PRINTLN("writeBytes: sz=%d, hdr=%d", (uint32_t)send_queue[0].len, (uint32_t) send_queue[0].buf[0]);

    send_queue_len--;
    for (int i = 0; i < send_queue_len; i++) {   // delete top item from queue
      send_queue[i] = send_queue[i + 1];
    }
  }

  Frame frame;
  if (xQueueReceive(recv_queue, &frame, 0) == pdTRUE) {
    memcpy(dest, frame.buf, frame.len);
    BLE_DEBUG_PRINTLN("readBytes: sz=%d, hdr=%d", (uint32_t) frame.len, (uint32_t) dest[0]);
    return frame.len;
  }

  if (deviceConnected != oldDeviceConnected) {
    if (!deviceConnected) {    // disconnecting
      clearBuffers();

      BLE_DEBUG_PRINTLN("SerialBLEInterface -> disconnecting...");

      if (_isEnabled) adv_restart_time = (millis() + ADVERT_RESTART_DELAY) | 1;   // disable() must stay invisible
    } else {
      BLE_DEBUG_PRINTLN("SerialBLEInterface -> stopping advertising");
      BLE_DEBUG_PRINTLN("SerialBLEInterface -> connecting...");
      // connecting
      // do stuff here on connecting
      pServer->getAdvertising()->stop();
      adv_restart_time = 0;
      _calm_at = 0;
      _restart_calm = false;
    }
    oldDeviceConnected = deviceConnected;
  }

  if (adv_restart_time && (long)(millis() - adv_restart_time) >= 0) {   // wrap-safe
    if (!_isEnabled) {
      adv_restart_time = 0;
    } else if (pServer->getConnectedCount() == 0) {
      BLE_DEBUG_PRINTLN("SerialBLEInterface -> re-starting advertising");
      startAdvertising(!_restart_calm);  // re-Start advertising
      adv_restart_time = 0;
    } else if (deviceConnected) {
      adv_restart_time = 0;   // a real (authenticated) link: no advertising wanted
    } else {
      adv_restart_time = (millis() + ADVERT_RESTART_DELAY) | 1;   // a failed-auth peer has not dropped yet: try again
      _restart_calm = false;
    }
  }
  if (_calm_at && !adv_restart_time && (long)(millis() - _calm_at) >= 0) {   // nobody came for a minute
    if (hasPeer()) {
      _calm_at = (millis() + ADVERT_FAST_MILLIS) | 1;   // one is just being let in
    } else {
      pServer->getAdvertising()->stop();
      _restart_calm = true;
      adv_restart_time = (millis() + ADVERT_STOP_DELAY) | 1;
    }
  }
  return 0;
}

bool SerialBLEInterface::isConnected() const {
  return deviceConnected;  //pServer != NULL && pServer->getConnectedCount() > 0;
}

#ifndef NO_PHONE_LOCATION
size_t SerialBLEInterface::takePhoneLocation(uint8_t dest[], size_t max) {
  size_t n = 0;
  portENTER_CRITICAL(&_loc_mux);
  if (_loc_new) {
    n = _loc_len < max ? _loc_len : max;
    memcpy(dest, _loc_buf, n);
    _loc_new = false;
  }
  portEXIT_CRITICAL(&_loc_mux);
  return n;
}

void SerialBLEInterface::setPhoneLocationStatus(const uint8_t src[], size_t len) {
  if (len > sizeof(_loc_status)) len = sizeof(_loc_status);
  portENTER_CRITICAL(&_loc_mux);
  memcpy(_loc_status, src, len);
  _loc_ver++;
  portEXIT_CRITICAL(&_loc_mux);
  if (pServer != NULL) publishLocStatus();
}

// The Bluetooth task (after a write) and loop() both put the state into the characteristic. The one that copied it
// before a change and writes it after would leave the old one there: it looks again and repeats.
void SerialBLEInterface::publishLocStatus() {
  BLECharacteristic* c = pLocCharacteristic;
  if (c == NULL) return;
  uint8_t st[PHONE_LOC_STATUS_LEN];
  uint32_t ver;
  bool changed;
  do {
    portENTER_CRITICAL(&_loc_mux);
    memcpy(st, _loc_status, sizeof(st));
    ver = _loc_ver;
    portEXIT_CRITICAL(&_loc_mux);
    c->setValue(st, sizeof(st));
    portENTER_CRITICAL(&_loc_mux);
    changed = ver != _loc_ver;
    portEXIT_CRITICAL(&_loc_mux);
  } while (changed);
}
#endif
