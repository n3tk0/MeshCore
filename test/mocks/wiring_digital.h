#pragma once
// test stand-in for the nRF52 core's wiring_digital.h (our InternalFS flash_cache.c)
static inline void ledOn(int pin) { (void)pin; }
static inline void ledOff(int pin) { (void)pin; }
