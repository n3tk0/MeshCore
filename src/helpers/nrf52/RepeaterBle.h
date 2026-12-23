#pragma once

// Bluetooth link to a repeater for the LoRa OTA app, when the phone is next to it: the console, the
// requests an admin sends over LoRa (status, telemetry, history) and the LoRa OTA packets (delta or whole
// image, staged and checked the same way), seconds instead of minutes. The Bluetooth DFU service stays
// too after `start ota`, so the Nordic DFU of stock apps still works.
//
// Opened by `start ble` / `start ota` from an admin (over LoRa or the serial console) for a window that
// ends after RBLE_WINDOW_MS with nothing going on. The reply carries a one-time code (random, new with
// every opening): the app must send it first, nothing else is served before.
//
// Frames (each GATT write / notification is a piece; bit 7 of the first byte: more pieces follow):
//   [type | 0x80 if more][payload...]
//   AUTH  1  app: [code 16 hex chars]      -> [1][status][our public key 32]
//   CLI   2  app: [command text]           -> [2][status][reply text]
//   REQ   3  app: [req_type][payload]      -> [3][status][reply as over LoRa, without its timestamp]
//   OTA   4  app: [0x40][op][args]         -> [4][status][LoRa OTA reply]   (DATA: no reply)
// status: 0 OK, 1 denied (no AUTH yet / wrong code), 2 unknown or bad frame.

#if defined(NRF52_PLATFORM)

#include <Arduino.h>

#define RBLE_FRAME_AUTH   1
#define RBLE_FRAME_CLI    2
#define RBLE_FRAME_REQ    3
#define RBLE_FRAME_OTA    4
#define RBLE_MORE         0x80

#define RBLE_OK           0
#define RBLE_DENIED       1
#define RBLE_BAD          2

#define RBLE_CODE_LEN     16                      // hex chars
#define RBLE_MAX_FRAME    300                     // one whole frame, reassembled
#define RBLE_QUEUE        12                      // whole frames waiting for the main loop (an OTA window is 8)
#define RBLE_WINDOW_MS    (10 * 60 * 1000UL)      // closes this long after the last admin frame / the opening
#define RBLE_MAX_TRIES    5                       // wrong codes before the window closes

// The 128-bit service and characteristics (the app has the same)
#define RBLE_UUID_SERVICE "6d630001-b5a3-f393-e0a9-e50e24dcca9e"
#define RBLE_UUID_RX      "6d630002-b5a3-f393-e0a9-e50e24dcca9e"   // app -> repeater: write / write without response
#define RBLE_UUID_TX      "6d630003-b5a3-f393-e0a9-e50e24dcca9e"   // repeater -> app: notify

class RepeaterBleHandler {
public:
  // A console command; reply has room for 160 chars + NUL.
  virtual void bleCli(char* command, char* reply) = 0;
  // A request as an admin sends it over LoRa (from its type byte on); returns the reply length (0: none).
  virtual int bleRequest(const uint8_t* req, size_t len, uint8_t* out, size_t max) = 0;
  // A LoRa OTA request (from OTA_REQ_TYPE on); returns the reply length (0: none, e.g. DATA).
  virtual int bleOta(const uint8_t* req, size_t len, uint8_t* out, size_t max) = 0;
  virtual const uint8_t* blePublicKey() = 0;   // 32 bytes
};

class RepeaterBle {
public:
  // Starts Bluetooth (the first time) and advertises as [name] for the window, with [code] (8 random
  // bytes) as the new one-time code; [dfu]: also the DFU service (`start ota`; it asks for no code, so not
  // for `start ble`). Writes the reply for the console: "OK - mac: .. code: ..".
  bool open(const char* name, const uint8_t* code, bool dfu, char* reply);
  void close();
  // Runs the frames that came in (the main loop: the console and flash are not for the Bluetooth task).
  void loop(RepeaterBleHandler& handler);
  bool isOpen() const { return _open; }
  bool isConnected() const;

  // Called from the Bluetooth task
  void onWrite(uint16_t conn, const uint8_t* data, uint16_t len);
  void onConnect(uint16_t conn);
  void onDisconnect(uint16_t conn);

private:
  struct Frame {
    uint16_t len;
    uint32_t gen;
    uint8_t data[RBLE_MAX_FRAME];
  };
  Frame _queue[RBLE_QUEUE];
  volatile uint8_t _head = 0, _tail = 0;   // _head: the Bluetooth task, _tail: the main loop
  uint8_t _part[RBLE_MAX_FRAME];           // a frame being reassembled (Bluetooth task only)
  uint16_t _part_len = 0;
  bool _part_bad = false;
  volatile uint32_t _gen = 0;              // +1 on each connect / disconnect: frames of an old link are dropped
  volatile uint16_t _conn = 0xFFFF;
  unsigned long _kick_at = 0;              // disconnect then (the DFU service was just added)
  bool _kick_pending = false;

  bool _started = false;
  bool _dfu = false;
  bool _open = false;
  bool _authed = false;
  uint32_t _auth_gen = 0xFFFFFFFFu;
  uint8_t _tries = 0;
  char _code[RBLE_CODE_LEN + 1];
  unsigned long _last = 0;
  uint8_t _out[RBLE_MAX_FRAME];

  bool start(const char* name);
  void advertise();
  void send(uint8_t type, uint8_t status, const uint8_t* data, size_t len, uint32_t gen);
  void run(RepeaterBleHandler& handler, const uint8_t* frame, size_t len, uint32_t gen);
};

extern RepeaterBle repeater_ble;

#endif
