#include "ThinkNodeM7Board.h"

void ThinkNodeM7Board::begin() {
  ESP32Board::begin();
}

void ThinkNodeM7Board::enterDeepSleep(uint32_t secs, int pin_wake_btn) {
  esp_deep_sleep_start();
}

void ThinkNodeM7Board::powerOff()  {
  ESP32Board::powerOff();   // display, LoRa, GPS off first
}

const char* ThinkNodeM7Board::getManufacturerName() const {
  return "Elecrow ThinkNode M7";
}
