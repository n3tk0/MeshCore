// SPDX-License-Identifier: GPL-3.0-only
#include <Arduino.h>
#include "target.h"

L2ProBoard board;

static SPIClass spi(FSPI);   // SPI2: the screen has SPI3 (the default of SPIClass) for itself
RADIO_CLASS radio = new Module(P_LORA_NSS, P_LORA_DIO_1, P_LORA_RESET, P_LORA_BUSY, spi);
WRAPPER_CLASS radio_driver(radio, board);

// Its port, which also shows each byte to gps_sky on the way to MeshCore.
class GpsPort : public HardwareSerial {
public:
  GpsPort() : HardwareSerial(1) { setRxBufferSize(4096); }   // 256 is a quarter of a second at 9600: a slow picture loses sentences
  int read() override { int c = HardwareSerial::read(); if (c >= 0) gps_sky.put((char)c, millis()); return c; }
};
l2::Sky gps_sky;
static GpsPort gps_port;

// The GPS has its power switch and reset on the expander, not on GPIOs.
// Quectel, L76K Hardware Design 3.5: after a cut the supply must stay down before it comes back, or the module starts in a
// state it does not leave by itself; the reset is held for 100 ms at least. So begin() and stop() only say what is wanted,
// and poll() does it step by step without making anyone wait. MeshCore turns the GPS on, off and on when it starts: that is
// one start now.
class L2ProGps : public NmeaGpsDriver {
  static constexpr uint32_t OFF_MS = 1500, RESET_MS = 150, SPEAK_MS = 1200, FEED_MS = 110;   // it takes AID-INI only about a second after its start; a message of 82 bytes takes 86 ms at 9600
  enum Step : uint8_t { DOWN, RESETTING, STARTING, UP } _step = DOWN;
  bool _want = false, _cold = false; uint32_t _at = 0; int _feed = -1;     // when the step began; DOWN: since the start, when the board cuts everything
  void cut() {
    if (_step == DOWN) return;
    if (_step != RESETTING) NmeaGpsDriver::stop();
    pinMode(PIN_GPS_TX, INPUT); pinMode(PIN_GPS_RX, INPUT);   // nothing flows into it through these when its power is off
    board.expSet(XP_GPS_RST, false);                          // nor through this one, when it is stopped in the middle of a start
    board.expSet(XP_GPS_PWR, false);
    _step = DOWN; _at = millis(); _feed = -1;
  }
public:
  using NmeaGpsDriver::NmeaGpsDriver;
  void begin() override { _want = true; }
  void reset() override {}                                 // a part of every start
  void stop() override { _want = false; cut(); }
  bool isActive() const override { return _want; }
  bool feeding() const { return _step == UP && _feed >= 0; }
  void feed() {
    if (_step != UP) return;                               // a start does it by itself
    uint8_t b[l2::GPS_AID_LEN]; int n = gps_hint ? gps_hint(b) : 0;
    if (n) gps_port.write(b, n);
    _feed = 0; _at = millis();
  }
  void again(bool cold) { cut(); _cold = cold; _want = true; }
  bool pollGpsSwitch() override {                          // MeshCore asks this all the time, for boards with a switch for the GPS
    uint32_t ms = millis();
    switch (_step) {
      case DOWN:
        if (!_want || ms - _at < OFF_MS) break;
        gps_sky.clear(ms);
        board.expSet(XP_GPS_RST, true);                    // active high: held until the power is steady
        board.expSet(XP_GPS_PWR, true);
        _step = RESETTING; _at = ms;
        break;
      case RESETTING:
        if (ms - _at < RESET_MS) break;
        board.expSet(XP_GPS_RST, false);
        NmeaGpsDriver::begin();
        _step = STARTING; _at = ms;
        break;
      case STARTING:
        if (ms - _at < SPEAK_MS) break;
        sendNmeaSentence("$PCAS04,7");                     // GPS, BeiDou and GLONASS
        if (_cold) sendNmeaSentence("$PCAS10,2");          // forget old satellites and an old place, it may have been switched off far away
        else {
          uint8_t b[l2::GPS_AID_LEN];
          int n = gps_hint ? gps_hint(b) : 0;
          if (n) gps_port.write(b, n);
        }
        _step = UP; _at = ms; _feed = _cold ? -1 : 0; _cold = false;      // the orbits come after the time
        break;
      case UP:
        if (_feed < 0 || ms - _at < FEED_MS) break;
        _at = ms;
        uint8_t b[l2::Orbits::LEN]; int n = gps_orbit ? gps_orbit(_feed, b) : 0;
        if (n) gps_port.write(b, n); else _feed = -1;
        break;
    }
    return false;
  }
};
int (*gps_hint)(uint8_t* out) = nullptr;
int (*gps_orbit)(int& i, uint8_t* out) = nullptr;

ESP32RTCClock fallback_clock;
AutoDiscoverRTCClock rtc_clock(fallback_clock);
static L2ProGps gps_driver(gps_port);
static MicroNMEALocationProvider gps(gps_driver, &rtc_clock);
EnvironmentSensorManager sensors(gps);
void gpsFeed() { gps_driver.feed(); }
bool gpsFeeding() { return gps_driver.feeding(); }
void gpsAgain(bool cold) { gps_driver.again(cold); }

#ifdef DISPLAY_CLASS
  DISPLAY_CLASS display;
  UITask ui_task(&board, &display);
#endif

void spareStart();   // UISpare.cpp
bool radio_init() {
  spareStart();                        // before main.cpp starts the file system: it would format a damaged one and make a new key
  fallback_clock.begin();
  rtc_clock.begin(Wire);
  return radio.std_init(&spi);
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(radio);
  return mesh::LocalIdentity(&rng);
}
