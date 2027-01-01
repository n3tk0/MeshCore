#pragma once

#include <Arduino.h>
#include "PhoneLocation.h"

#define MAX_FRAME_SIZE  176   // +4 for transport codes (region scoping)

class BaseSerialInterface {
protected:
  BaseSerialInterface() { }

public:
  virtual void enable() = 0;
  virtual void disable() = 0;
  virtual bool isEnabled() const = 0;

  virtual bool isConnected() const = 0;
  virtual void loop() {};

  virtual bool isWriteBusy() const = 0;
  virtual size_t writeFrame(const uint8_t src[], size_t len) = 0;
  virtual size_t checkRecvFrame(uint8_t dest[]) = 0;

  // Phone location (a GATT characteristic of its own, next to the UART service): our Android app writes
  // the phone's fix there without touching the UART stream another app uses. Transports without it
  // return 0. takePhoneLocation() hands over the newest write once (up to `max` bytes).
#ifndef NO_PHONE_LOCATION
  virtual size_t takePhoneLocation(uint8_t dest[], size_t max) { (void)dest; (void)max; return 0; }
  // what a read of that characteristic returns (state for the app), see PhoneLocation.h
  virtual void setPhoneLocationStatus(const uint8_t src[], size_t len) { (void)src; (void)len; }
#endif
};
