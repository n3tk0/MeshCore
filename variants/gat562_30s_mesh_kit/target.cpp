#include <Arduino.h>
#include "target.h"
#include <helpers/ArduinoHelpers.h>

GAT56230SMeshKitBoard board;

#ifndef PIN_USER_BTN
  #define PIN_USER_BTN (-1)
#endif


#ifdef DISPLAY_CLASS
  DISPLAY_CLASS display;
  MomentaryButton user_btn(PIN_USER_BTN, 1000, true, true, false);
  MomentaryButton joystick_left(JOYSTICK_LEFT, 1000, true, true, false);
  MomentaryButton joystick_right(JOYSTICK_RIGHT, 1000, true, true, false);
  MomentaryButton back_btn(PIN_BACK_BTN, 1000, true, true, true);
  UITask ui_task(&board, &display);
#endif


RADIO_CLASS radio = new Module(P_LORA_NSS, P_LORA_DIO_1, P_LORA_RESET, P_LORA_BUSY, SPI);

WRAPPER_CLASS radio_driver(radio, board);

VolatileRTCClock fallback_clock;
AutoDiscoverRTCClock rtc_clock(fallback_clock);

#if ENV_INCLUDE_GPS && defined(GPS_SERIAL_ONLY)
  // the companion: only the board's own serial L76K, without the RAK12500 (I2C) driver
  #include <helpers/sensors/MicroNMEALocationProvider.h>
  NmeaGpsDriver gps_driver(Serial1);
  MicroNMEALocationProvider location(gps_driver, &rtc_clock);
  EnvironmentSensorManager sensors(location);
#elif ENV_INCLUDE_GPS
  #include <helpers/sensors/RakLocationProvider.h>
  RakI2cGpsDriver gps_driver;
  RakLocationProvider location(gps_driver, &rtc_clock);
  EnvironmentSensorManager sensors(location);
#else
  EnvironmentSensorManager sensors;
#endif

bool radio_init() {
  rtc_clock.begin(Wire);
  return radio.std_init(&SPI);
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(radio);
  return mesh::LocalIdentity(&rng);  // create new random identity
}
