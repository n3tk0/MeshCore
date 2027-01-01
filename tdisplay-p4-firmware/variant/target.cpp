// SPDX-License-Identifier: GPL-3.0-only
#include <Arduino.h>
#include "target.h"

P4Board board;

static SPIClass spi(FSPI);

// The radio's RESET and DIO1 are pins of the expander. RadioLib sees them as two pins of its own (100 and 101) and
// this HAL moves them through I2C. Nobody calls the interrupt: RadioLibWrapper asks the chip's flags (RADIO_IRQ_POLL).
static constexpr uint32_t VPIN_DIO1 = 100, VPIN_RST = 101;
class P4RadioHal : public ArduinoHal {
public:
  P4RadioHal(SPIClass& s) : ArduinoHal(s, SPISettings(8000000, MSBFIRST, SPI_MODE0)) {}
  void pinMode(uint32_t pin, uint32_t mode) override {
    if (pin == VPIN_RST) return;                         // an output from the first expSet()
    if (pin == VPIN_DIO1) { board.expInput(XP_RADIO_DIO1); return; }
    ArduinoHal::pinMode(pin, mode);
  }
  void digitalWrite(uint32_t pin, uint32_t value) override {
    if (pin == VPIN_RST) { board.expSet(XP_RADIO_RST, value); return; }
    if (pin == VPIN_DIO1) return;
    ArduinoHal::digitalWrite(pin, value);
  }
  uint32_t digitalRead(uint32_t pin) override {
    if (pin == VPIN_DIO1) { uint16_t v; return board.expRead(v) && (v & 1 << XP_RADIO_DIO1) ? 1 : 0; }
    if (pin == VPIN_RST) return 1;
    return ArduinoHal::digitalRead(pin);
  }
  void attachInterrupt(uint32_t pin, void (*cb)(void), uint32_t mode) override { if (pin < VPIN_DIO1) ArduinoHal::attachInterrupt(pin, cb, mode); }
  void detachInterrupt(uint32_t pin) override { if (pin < VPIN_DIO1) ArduinoHal::detachInterrupt(pin); }
};
static P4RadioHal radio_hal(spi);
static CustomSX1262 sx1262(new Module(&radio_hal, P_LORA_NSS, VPIN_DIO1, VPIN_RST, P_LORA_BUSY));
static CustomLR2021 lr2021(new Module(&radio_hal, P_LORA_NSS, VPIN_DIO1, VPIN_RST, P_LORA_BUSY));
static PhysicalLayer* radio_chip = &sx1262;        // for radio_new_identity() before the start, as on the other boards
// the wrapper of the chip that answered is made in this memory at the start; until then nobody uses it
alignas(CustomLR2021Wrapper) alignas(CustomSX1262Wrapper) static uint8_t wrapper_mem[sizeof(CustomLR2021Wrapper) > sizeof(CustomSX1262Wrapper) ? sizeof(CustomLR2021Wrapper) : sizeof(CustomSX1262Wrapper)];
RadioLibWrapper& radio_driver = *reinterpret_cast<RadioLibWrapper*>(wrapper_mem);
static bool is_lr2021 = false;
bool radioIsLr2021() { return is_lr2021; }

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
    board.expSet(XP_GPS_WAKE, false);                         // the L76K sleeps; its power is the board's 3.3 V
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
        board.expSet(XP_GPS_WAKE, true);
        _step = RESETTING; _at = ms;
        break;
      case RESETTING:
        if (ms - _at < RESET_MS) break;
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

// RF switch of the LR2021 board (LILYGO LR2021 868/915 V1.0): DIO8 for sub-GHz receive and transmit, DIO6/DIO7/DIO10 for 2.4 GHz
static const uint32_t LR_SW_PINS[Module::RFSWITCH_MAX_PINS] = { RADIOLIB_LR2021_DIO6, RADIOLIB_LR2021_DIO7, RADIOLIB_LR2021_DIO8, RADIOLIB_LR2021_DIO10, RADIOLIB_NC };
static const Module::RfSwitchMode_t LR_SW_TABLE[] = {
  { LR2021::MODE_STBY,  { LOW,  LOW,  LOW,  LOW  } },
  { LR2021::MODE_RX,    { LOW,  LOW,  HIGH, LOW  } },
  { LR2021::MODE_TX,    { LOW,  LOW,  HIGH, LOW  } },
  { LR2021::MODE_RX_HF, { HIGH, LOW,  LOW,  HIGH } },
  { LR2021::MODE_TX_HF, { LOW,  HIGH, LOW,  HIGH } },
  END_OF_MODE_TABLE,
};

static void radioReset() {
  board.expSet(XP_RADIO_RST, false); delay(2);
  board.expSet(XP_RADIO_RST, true); delay(20);
}

void spareStart();   // UISpare.cpp
bool radio_init() {
  printf("storage and radio\n");
  spareStart();                        // before main.cpp starts the file system: it would format a damaged one and make a new key
  fallback_clock.begin();
  rtc_clock.begin(Wire);
  board.expInput(XP_RADIO_DIO1);
  radioReset();
  if (sx1262.std_init(&spi)) {
    new (wrapper_mem) CustomSX1262Wrapper(sx1262, board);
    radio_chip = &sx1262;
    printf("radio: SX1262\n");
    return true;
  }
  radioReset();
  lr2021.setRfSwitchTable(LR_SW_PINS, LR_SW_TABLE);
  if (lr2021.std_init(&spi)) {
    new (wrapper_mem) CustomLR2021Wrapper(lr2021, board);
    radio_chip = &lr2021; is_lr2021 = true;
    printf("radio: LR2021\n");
    return true;
  }
  new (wrapper_mem) CustomSX1262Wrapper(sx1262, board);   // something for the rest to hold on to; main.cpp shows the error
  return false;
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(*radio_chip);
  return mesh::LocalIdentity(&rng);
}
