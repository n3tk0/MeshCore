#pragma once

#include "../BaseSerialInterface.h"
#include "../PhoneLocation.h"
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

class SerialBLEInterface : public BaseSerialInterface, BLESecurityCallbacks, BLEServerCallbacks, BLECharacteristicCallbacks {
  BLEServer *pServer;
  BLEService *pService;
  BLECharacteristic * pTxCharacteristic;
  BLECharacteristic * pRxCharacteristic;
  BLECharacteristic * pLocCharacteristic;   // phone location, see PhoneLocation.h (in the UART service here)
  BLE2902 * pTxNotify;
  portMUX_TYPE _loc_mux = portMUX_INITIALIZER_UNLOCKED;
  uint8_t _loc_buf[PHONE_LOC_WRITE_LEN];
  uint8_t _loc_len;
  bool _loc_new;
  uint8_t _loc_status[PHONE_LOC_STATUS_LEN];
  uint32_t _loc_ver = 0;      // counts the changes of _loc_status
  void publishLocStatus();
  char _dev_name[32+16];
  bool _service_started = false;  // NimBLE: start() once for each build()
  bool _advert_ready;             // the advertising object outlives a powerDown() (Bluedroid; NimBLE makes a new one)
  bool _calm, _modem_sleep;
  bool _restart_calm;             // adv_restart_time starts the slow one
  unsigned long _calm_at;         // when the advertising becomes slower, 0 = it does not
  bool deviceConnected;
  bool oldDeviceConnected;
  bool _isEnabled;
  uint16_t last_conn_id;
  uint32_t _pin_code;
  unsigned long _last_write;
  unsigned long adv_restart_time;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];
  };

  #define FRAME_QUEUE_SIZE  4
  StaticQueue_t recv_queue_state;
  uint8_t recv_queue_storage[FRAME_QUEUE_SIZE * sizeof(Frame)];
  QueueHandle_t recv_queue;
  int send_queue_len;
  Frame send_queue[FRAME_QUEUE_SIZE];

  void clearBuffers();
  bool build();                   // false: the Bluetooth stack did not start
  void startAdvertising(bool fast);

protected:
  // BLESecurityCallbacks methods
  uint32_t onPassKeyRequest() override;
  void onPassKeyNotify(uint32_t pass_key) override;
  bool onConfirmPIN(uint32_t pass_key) override;
  bool onSecurityRequest() override;
#if defined(CONFIG_NIMBLE_ENABLED)   // the NimBLE host of Arduino 3.x, e.g. an ESP32-P4 with its radio in an ESP32-C6 (ESP-Hosted)
  void onAuthenticationComplete(ble_gap_conn_desc* desc) override;
  void onAuthenticationComplete(ble_gap_conn_desc* desc, int status) override;
#else
  void onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) override;
#endif

  // BLEServerCallbacks methods
  void onConnect(BLEServer* pServer) override;
#if defined(CONFIG_NIMBLE_ENABLED)
  void onConnect(BLEServer* pServer, ble_gap_conn_desc* desc) override;
  void onMtuChanged(BLEServer* pServer, ble_gap_conn_desc* desc, uint16_t mtu) override;
#else
  void onConnect(BLEServer* pServer, esp_ble_gatts_cb_param_t *param) override;
  void onMtuChanged(BLEServer* pServer, esp_ble_gatts_cb_param_t* param) override;
#endif
  void onDisconnect(BLEServer* pServer) override;

  // BLECharacteristicCallbacks methods
#if defined(CONFIG_NIMBLE_ENABLED)
  void onWrite(BLECharacteristic* pCharacteristic, ble_gap_conn_desc* desc) override;
#else
  void onWrite(BLECharacteristic* pCharacteristic, esp_ble_gatts_cb_param_t* param) override;
#endif

public:
  SerialBLEInterface() {
    pServer = NULL;
    pService = NULL;
    pTxCharacteristic = pRxCharacteristic = pLocCharacteristic = NULL;
    _loc_len = 0;
    _loc_new = false;
    memset(_loc_status, 0, sizeof(_loc_status));
    _loc_status[0] = 1; _loc_status[2] = _loc_status[3] = 0xFF;
    pTxNotify = NULL;
    _dev_name[0] = 0;
    _advert_ready = _calm = _modem_sleep = _restart_calm = false;
    _calm_at = 0;
    deviceConnected = false;
    oldDeviceConnected = false;
    adv_restart_time = 0;
    _isEnabled = false;
    _last_write = 0;
    last_conn_id = 0;
    recv_queue = xQueueCreateStatic(
      FRAME_QUEUE_SIZE, sizeof(Frame), recv_queue_storage, &recv_queue_state
    );
    send_queue_len = 0;
  }

  /**
   * init the BLE interface.
   * @param prefix   a prefix for the device name
   * @param name  IN/OUT - a name for the device (combined with prefix). If "@@MAC", is modified and returned
   * @param pin_code   the BLE security pin
   */
  void begin(const char* prefix, char* name, uint32_t pin_code);

  // Power, for a UI that wants more than enable() / disable(), which leave the whole stack and its controller running.
  // powerDown(): both go away and give back their memory; needed before light sleep.
  // powerUp(): builds them again, enable() comes after it. Takes up to a second and may run in a task of its own.
  // false = not enough memory, nothing is left half started.
  void powerDown();
  bool powerUp();
  bool hasPeer() const { return pServer != NULL && pServer->getConnectedCount() > 0; }   // also one that has not given the pin yet
  // advertise fast only for the first minute, then about twice a second
  void setCalmAdvertising(bool on) { _calm = on; }
  void hurry();                     // fast for a minute again
  // the controller switches its radio off between the events; from the next powerUp() on
  void setModemSleep(bool on) { _modem_sleep = on; }

  // BaseSerialInterface methods
  void enable() override;
  void disable() override;
  bool isEnabled() const override { return _isEnabled; }

  bool isConnected() const override;

  bool isWriteBusy() const override;
  size_t writeFrame(const uint8_t src[], size_t len) override;
  size_t checkRecvFrame(uint8_t dest[]) override;
#ifndef NO_PHONE_LOCATION
  size_t takePhoneLocation(uint8_t dest[], size_t max) override;
  void setPhoneLocationStatus(const uint8_t src[], size_t len) override;
#endif
};

#if BLE_DEBUG_LOGGING && ARDUINO
  #include <Arduino.h>
  #define BLE_DEBUG_PRINT(F, ...) Serial.printf("BLE: " F, ##__VA_ARGS__)
  #define BLE_DEBUG_PRINTLN(F, ...) Serial.printf("BLE: " F "\n", ##__VA_ARGS__)
#else
  #define BLE_DEBUG_PRINT(...) {}
  #define BLE_DEBUG_PRINTLN(...) {}
#endif
