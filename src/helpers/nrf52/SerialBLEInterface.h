#pragma once

#include "../BaseSerialInterface.h"
#include "../PhoneLocation.h"
#include <bluefruit.h>

// Peripheral links: 2 lets a second central (our Android app on another device, for the phone's
// location) connect while the messaging app holds the first. Falls back to 1 when the SoftDevice
// RAM does not fit. -D BLE_MAX_LINKS=1 keeps the old single link.
#ifndef BLE_MAX_LINKS
#define BLE_MAX_LINKS 2
#endif

#ifndef BLE_TX_POWER
#define BLE_TX_POWER 4
#endif

class SerialBLEInterface : public BaseSerialInterface {
  BLEDfu bledfu;
  BLEUart bleuart;
  BLEService locsvc;
  BLECharacteristic locchr;
  // newest phone location write (BLE task writes, loop() takes); seq odd while being written
  volatile uint8_t _loc_len;
  volatile uint32_t _loc_seq, _loc_taken;
  uint8_t _loc_buf[PHONE_LOC_WRITE_LEN];
  volatile uint32_t _loc_ver = 0;              // counts the changes of _loc_status
  void publishLocStatus();
  uint8_t _loc_status[PHONE_LOC_STATUS_LEN];   // what a read returns; put back over each write at once
  uint8_t _max_links;                     // what the SoftDevice was started with (1 or 2)
  // the second link: not the messaging app's. It may write the location; if it sends a UART frame
  // while the first link has sent none, the two swap (the one that talks is the app's).
  volatile uint16_t _aux_handle;
  volatile unsigned long _aux_active;     // millis() of connect / passkey / location write on it
  bool _aux_kick;
  unsigned long _aux_kick_at, _aux_retry_at;
  bool _isEnabled;
  bool _isDeviceConnected;
  volatile uint16_t _conn_handle;
  volatile unsigned long _conn_started;   // millis() at connect (or at our disconnect request)
  volatile bool _pairing[BLE_MAX_LINKS + 1];   // by connection handle: pairing started there (PIN may be typed)
  bool isPairing(uint16_t h) const { return h < sizeof(_pairing) && _pairing[h]; }
  void setPairing(uint16_t h, bool on) { if (h < sizeof(_pairing)) _pairing[h] = on; }
  volatile unsigned long _secured_at;     // millis() when the link got encrypted
  volatile bool _got_frame;               // the phone sent at least one frame on this link
  bool _secure_kick;                      // we asked the SoftDevice to drop an unsecured link
  bool _kick_failed;                      // ... and it refused: asked again every second
  unsigned long _kick_retry_at;           // millis() of the last refused disconnect request
  unsigned long _last_health_check;
  unsigned long _last_retry_attempt;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];
  };

  #define FRAME_QUEUE_SIZE  12
  
  uint8_t send_queue_len;
  Frame send_queue[FRAME_QUEUE_SIZE];
  
  // recv_queue is a single-producer/single-consumer ring: onBleUartRX() runs in the
  // Bluefruit callback task and only advances recv_tail, checkRecvFrame() runs in
  // loop() and only advances recv_head. BLE events request a flush via _flush_req
  // instead of touching the queues from another task.
  volatile uint8_t recv_head;
  volatile uint8_t recv_tail;
  Frame recv_queue[FRAME_QUEUE_SIZE];
  volatile bool _flush_req;
  volatile uint8_t _flush_upto;   // recv_tail when the flush was requested

  void clearBuffers();
  // called from the BLE task: only frames queued until now are dropped, so the app's first
  // commands after connecting survive a loop() that is late to process the flush
  bool forgetLink(uint16_t handle);
  void requestFlush() { _flush_upto = recv_tail; __DMB(); _flush_req = true; }
  void shiftSendQueueLeft();
  bool isValidConnection(uint16_t handle, bool requireWaitingForSecurity = false) const;
  bool isAdvertising() const;
  void checkStaleConnection(unsigned long now);
  static void onConnect(uint16_t connection_handle);
  static void onDisconnect(uint16_t connection_handle, uint8_t reason);
  static void onSecured(uint16_t connection_handle);
  static bool onPairingPasskey(uint16_t connection_handle, uint8_t const passkey[6], bool match_request);
  static void onPairingComplete(uint16_t connection_handle, uint8_t auth_status);
  static void onBLEEvent(ble_evt_t* evt);
  static void onBleUartRX(uint16_t conn_handle);
  static void onLocWrite(uint16_t conn_handle, BLECharacteristic* chr, uint8_t* data, uint16_t len);
  void checkAuxConnection();
  void advertiseIfRoom();
  void promoteAux(uint16_t gone);         // BLE task: the first link went away

public:
  SerialBLEInterface() {
    _isEnabled = false;
    _isDeviceConnected = false;
    _conn_handle = BLE_CONN_HANDLE_INVALID;
    _conn_started = 0;
    for (auto& p : _pairing) p = false;
    _secured_at = 0;
    _got_frame = false;
    _secure_kick = false;
    _kick_failed = false;
    _kick_retry_at = 0;
    _last_health_check = 0;
    _last_retry_attempt = 0;
    send_queue_len = 0;
    recv_head = recv_tail = 0;
    _flush_req = false;
    _flush_upto = 0;
    _loc_len = 0;
    _loc_seq = _loc_taken = 0;
    memset(_loc_status, 0, sizeof(_loc_status));
    _loc_status[0] = 1; _loc_status[2] = _loc_status[3] = 0xFF;
    _max_links = 1;
    _aux_handle = BLE_CONN_HANDLE_INVALID;
    _aux_active = 0;
    _aux_kick = false;
    _aux_kick_at = _aux_retry_at = 0;
  }

  /**
   * init the BLE interface.
   * @param prefix   a prefix for the device name
   * @param name  IN/OUT - a name for the device (combined with prefix). If "@@MAC", is modified and returned
   * @param pin_code   the BLE security pin
   */
  void begin(const char* prefix, char* name, uint32_t pin_code);

  void disconnect();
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
