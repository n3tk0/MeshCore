#if defined(NRF52_PLATFORM) && !defined(NO_REPEATER_BLE)

#include <helpers/nrf52/RepeaterBle.h>
#include <bluefruit.h>

RepeaterBle repeater_ble;

// RBLE_UUID_* as the SoftDevice wants them: least significant byte first
static const uint8_t UUID_SERVICE[16] = {0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x63, 0x6d};
static const uint8_t UUID_RX[16]      = {0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x63, 0x6d};
static const uint8_t UUID_TX[16]      = {0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x63, 0x6d};

static BLEDfu rble_dfu;   // the Nordic DFU of stock apps and of our app for stock firmware; `start ota` only
static BLEService rble_service(UUID_SERVICE);
static BLECharacteristic rble_rx(UUID_RX);
static BLECharacteristic rble_tx(UUID_TX);

static void rble_write_cb(uint16_t conn, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
  (void)chr;
  repeater_ble.onWrite(conn, data, len);
}
static void rble_connect_cb(uint16_t conn) { repeater_ble.onConnect(conn); }
static void rble_disconnect_cb(uint16_t conn, uint8_t reason) {
  (void)reason;
  repeater_ble.onDisconnect(conn);
}

static void hexOut(char* dest, const uint8_t* src, size_t n) {
  static const char digits[] = "0123456789ABCDEF";
  for (size_t i = 0; i < n; i++) {
    dest[i * 2] = digits[src[i] >> 4];
    dest[i * 2 + 1] = digits[src[i] & 15];
  }
  dest[n * 2] = 0;
}

bool RepeaterBle::start(const char* name) {
  if (_started) return true;
  // all config*() before begin(): the most bandwidth (MTU 247, long events) as for the DFU
  Bluefruit.configPrphBandwidth(BANDWIDTH_MAX);
  Bluefruit.configPrphConn(247, 100, 16, 16);   // 100 (125 ms) as BANDWIDTH_MAX: MIN here undid its long events
  if (!Bluefruit.begin(1, 0)) return false;
  Bluefruit.autoConnLed(false);   // no blue LED on a repeater up a mast
  Bluefruit.setTxPower(4);
  Bluefruit.setName(name);
  Bluefruit.Periph.setConnectCallback(rble_connect_cb);
  Bluefruit.Periph.setDisconnectCallback(rble_disconnect_cb);
  Bluefruit.Periph.setConnInterval(6, 12);   // 7.5..15 ms: fast for the OTA windows

  rble_service.begin();
  rble_rx.setProperties(CHR_PROPS_WRITE | CHR_PROPS_WRITE_WO_RESP);
  rble_rx.setPermission(SECMODE_NO_ACCESS, SECMODE_OPEN);
  rble_rx.setMaxLen(244);
  rble_rx.setWriteCallback(rble_write_cb);
  rble_rx.begin();
  rble_tx.setProperties(CHR_PROPS_NOTIFY);
  rble_tx.setPermission(SECMODE_OPEN, SECMODE_NO_ACCESS);
  rble_tx.setMaxLen(244);
  rble_tx.begin();

  _started = true;
  return true;
}

void RepeaterBle::advertise() {
  Bluefruit.Advertising.stop();
  Bluefruit.Advertising.clearData();
  Bluefruit.ScanResponse.clearData();
  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addService(rble_service);
  Bluefruit.ScanResponse.addName();
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(32, 244);   // 20 ms for 30 s, then 152.5 ms
  Bluefruit.Advertising.setFastTimeout(30);
  Bluefruit.Advertising.start(0);               // until close()
}

bool RepeaterBle::open(const char* name, const uint8_t* code, bool dfu, char* reply) {
  if (!start(name)) {
    strcpy(reply, "Err - Bluetooth did not start");
    return false;
  }
  // the DFU service takes no code: only after `start ota`, then until the restart (a service cannot go)
  if (dfu && !_dfu) {
    rble_dfu.begin();
    _dfu = true;
    // its services change: whoever is connected goes, after this reply has reached them
    if (isConnected()) {
      _kick_at = millis() + 500;
      _kick_pending = true;
    }
  }
  hexOut(_code, code, RBLE_CODE_LEN / 2);
  _tries = 0;
  _authed = false;   // a new code: whoever is connected sends it again
  _auth_gen = 0xFFFFFFFFu;
  _last = millis();
  _open = true;
  Bluefruit.Advertising.restartOnDisconnect(true);   // before checking isConnected(): avoid race with onDisconnect()
  if (!isConnected()) advertise();

  uint8_t mac[6];
  memset(mac, 0, sizeof(mac));
  Bluefruit.getAddr(mac);
  // "OK - mac:" first, as upstream's `start ota`, so stock apps still find the address
  sprintf(reply, "OK - mac: %02X:%02X:%02X:%02X:%02X:%02X code: %s ble: %lu min", mac[5], mac[4], mac[3], mac[2],
          mac[1], mac[0], _code, RBLE_WINDOW_MS / 60000UL);
  return true;
}

void RepeaterBle::close() {
  if (!_started) return;
  _open = false;
  _authed = false;
  _kick_pending = false;
  _last = millis();   // the 60 s grace for a client still connected runs from now
  memset(_code, 0, sizeof(_code));
  Bluefruit.Advertising.restartOnDisconnect(false);
  Bluefruit.Advertising.stop();
  uint16_t c = _conn;
  if (c != 0xFFFF) Bluefruit.disconnect(c);
}

bool RepeaterBle::isConnected() const { return _conn != 0xFFFF; }

void RepeaterBle::onConnect(uint16_t conn) {
  _conn = conn;
  _gen++;
  _part_len = 0;
  _part_bad = false;
  // the most the phone takes, for 244-byte pieces
  BLEConnection* c = Bluefruit.Connection(conn);
  if (c) c->requestMtuExchange(247);
}

void RepeaterBle::onDisconnect(uint16_t conn) {
  (void)conn;
  _conn = 0xFFFF;
  _gen++;
  _part_len = 0;
}

void RepeaterBle::onWrite(uint16_t conn, const uint8_t* data, uint16_t len) {
  (void)conn;
  if (len == 0) return;
  bool more = (data[0] & RBLE_MORE) != 0;
  // the first byte of each piece repeats the frame type; only the first piece's is kept
  const uint8_t* body = _part_len == 0 ? data : &data[1];
  uint16_t n = _part_len == 0 ? len : len - 1;
  if (_part_len + n > RBLE_MAX_FRAME) {
    _part_bad = true;
  } else {
    memcpy(&_part[_part_len], body, n);
    _part_len += n;
  }
  if (more) return;
  if (!_part_bad && _part_len > 0) {
    uint8_t next = (_head + 1) % RBLE_QUEUE;
    if (next != _tail) {   // full: dropped (an OTA DATA is sent again from the STATUS)
      Frame& f = _queue[_head];
      memcpy(f.data, _part, _part_len);
      f.data[0] &= ~RBLE_MORE;
      f.len = _part_len;
      f.gen = _gen;
      __DMB();   // the frame is written before the main loop can see it
      _head = next;
    }
  }
  _part_len = 0;
  _part_bad = false;
}

void RepeaterBle::send(uint8_t type, uint8_t status, const uint8_t* data, size_t len, uint32_t gen) {
  if (_gen != gen) return;
  uint16_t c = _conn;
  if (c == 0xFFFF) return;
  BLEConnection* conn = Bluefruit.Connection(c);
  uint16_t mtu = conn ? conn->getMtu() : 23;
  size_t piece = mtu > 3 ? (size_t)(mtu - 3) : 20;
  if (piece < 20) piece = 20;
  if (piece > 244) piece = 244;
  // [type][status][data...], cut into pieces that each start with the type byte
  uint8_t buf[244];
  size_t sent = 0;
  bool first = true;
  do {
    size_t at = 1;
    if (first) buf[at++] = status;
    size_t take = len - sent;
    if (take > piece - at) take = piece - at;
    if (take > 0) memcpy(&buf[at], &data[sent], take);
    sent += take;
    buf[0] = type | (sent < len ? RBLE_MORE : 0);
    if (_gen != gen) return;
    if (!rble_tx.notify(c, buf, at + take)) return;   // gone, or notifications not on
    first = false;
  } while (sent < len);
}

void RepeaterBle::run(RepeaterBleHandler& handler, const uint8_t* frame, size_t len, uint32_t gen) {
  uint8_t type = frame[0];
  const uint8_t* body = &frame[1];
  size_t n = len - 1;

  if (type == RBLE_FRAME_AUTH) {
    if (n == RBLE_CODE_LEN && _code[0] && memcmp(body, _code, RBLE_CODE_LEN) == 0) {
      _authed = true;
      _auth_gen = gen;   // the link the frame came on, not one that may have replaced it since
      _last = millis();
      _tries = 0;
      send(RBLE_FRAME_AUTH, RBLE_OK, handler.blePublicKey(), 32, gen);
    } else {
      send(RBLE_FRAME_AUTH, RBLE_DENIED, NULL, 0, gen);
      if (++_tries >= RBLE_MAX_TRIES) close();   // someone guessing: `start ble` again for a new code
    }
    return;
  }
  if (!_authed || _auth_gen != gen) {
    send(type, RBLE_DENIED, NULL, 0, gen);
    return;
  }
  _last = millis();   // only an admin's frames keep the window open
  if (type == RBLE_FRAME_CLI) {
    char command[RBLE_MAX_FRAME];
    if (n >= sizeof(command)) n = sizeof(command) - 1;
    memcpy(command, body, n);
    command[n] = 0;
    char reply[161 + 8];
    reply[0] = 0;
    handler.bleCli(command, reply);
    reply[160] = 0;
    send(RBLE_FRAME_CLI, RBLE_OK, (const uint8_t*)reply, strlen(reply), gen);
  } else if (type == RBLE_FRAME_REQ) {
    if (n == 0) {
      send(type, RBLE_BAD, NULL, 0, gen);
      return;
    }
    int r = handler.bleRequest(body, n, _out, sizeof(_out) - 2);
    send(type, r > 0 ? RBLE_OK : RBLE_BAD, _out, r > 0 ? r : 0, gen);
  } else if (type == RBLE_FRAME_OTA) {
    int r = handler.bleOta(body, n, _out, sizeof(_out) - 2);
    if (r > 0) send(type, RBLE_OK, _out, r, gen);
  } else {
    send(type, RBLE_BAD, NULL, 0, gen);
  }
}

void RepeaterBle::loop(RepeaterBleHandler& handler) {
  if (!_started) return;
  if (_authed && _auth_gen != _gen) _authed = false;
  while (_tail != _head) {
    __DMB();
    Frame& f = _queue[_tail];
    if (f.gen == _gen && _open && f.len > 0) run(handler, f.data, f.len, f.gen);
    __DMB();   // done with the slot before the Bluetooth task may reuse it
    _tail = (_tail + 1) % RBLE_QUEUE;
  }
  if (_kick_pending && (long)(millis() - _kick_at) >= 0) {
    _kick_pending = false;
    uint16_t c = _conn;
    if (c != 0xFFFF) Bluefruit.disconnect(c);
  }
  if (_open && (unsigned long)(millis() - _last) >= RBLE_WINDOW_MS) close();   // nothing for 10 min
  if (!_open) {   // e.g. a DFU client still connected after close(): not for long
    uint16_t c = _conn;
    if (c != 0xFFFF && (unsigned long)(millis() - _last) >= 60000UL) {
      Bluefruit.disconnect(c);
      _last = millis();   // once a minute, not on every loop until it is gone
    }
  }
}

#endif
