#pragma once

// Desktop screen simulator: the hardware of the Faketec companion, driven by the scenario.

#include <Arduino.h>
#include <MeshCore.h>
#include <helpers/ui/RotaryInput.h>
#include <helpers/SensorManager.h>

#define BUTTON_EVENT_NONE        0
#define BUTTON_EVENT_CLICK       1
#define BUTTON_EVENT_LONG_PRESS  2
#define BUTTON_EVENT_DOUBLE_CLICK 3

class SimButton {
  int _queue[16];
  int _n = 0;
public:
  void begin() { }
  void setDebounce(int, bool = false) { }
  void wakeOnChange() { }
  void end() { }
  bool isPressed() const { return false; }   // the sim has no held buttons (no power-off combo)
  void cancelClick() { }
  void push(int ev) { if (_n < 16) _queue[_n++] = ev; }
  int check() {
    if (_n == 0) return BUTTON_EVENT_NONE;
    int ev = _queue[0];
    memmove(_queue, _queue + 1, sizeof(int) * --_n);
    return ev;
  }
};

class SimRotary : public RotaryInput {
  int _pending = 0;   // + next, - prev
  RotaryInputMode _mode = RotaryInputMode::Encoder;
public:
  bool buttons = false;   // what the sim pretends is fitted (5-way instead of the encoder), found out like on the device
  uint8_t dirs = 0;       // directions held, as the 5-way would report them
  uint8_t directions() override { return _mode == RotaryInputMode::FiveWay ? dirs : 0; }
  bool begin() override { return true; }
  bool isReady() const override { return true; }
  void setMode(RotaryInputMode mode) override { _mode = mode; }
  RotaryInputMode mode() const override { return _mode; }
  void turn(int n) { _pending += n; }
  RotaryInputEvent poll() override {
    if (_pending == 0) return RotaryInputEvent::None;
    if (_mode == RotaryInputMode::Detect) _mode = buttons ? RotaryInputMode::FiveWay : RotaryInputMode::Encoder;
    if (_pending > 0) { _pending--; return RotaryInputEvent::Next; }
    _pending++;
    return RotaryInputEvent::Prev;
  }
};

class SimBoard : public mesh::MainBoard {
public:
  uint16_t mv = 3920;
  bool external = false;
  uint16_t getBattMilliVolts() override { return mv; }
  const char* getManufacturerName() const override { return "Faketec sim"; }
  void reboot() override { }
  void powerOff() override;   // display off, like the real board
  uint8_t getStartupReason() const override { return 0; }
  bool isExternalPowered() override { return external; }
};

class SimRadio {
public:
  uint32_t recv = 0;
  float snr = 6.5f;
  uint32_t getPacketsRecv() const { return recv; }
  float getLastSNR() const { return snr; }
  float rssi = -92;
  float idle = -118;    // what the idle channel reads (Spectrum); 0 = no live reading (receive power save)
  uint32_t sent = 37;
  float getLastRSSI() const { return rssi; }
  uint32_t getPacketsSent() const { return sent; }
  bool sampleIdleRSSI(float& r) { if (idle == 0) return false; r = idle; return true; }
  bool sampleFreqRSSI(float freq, float orig_freq, float, uint8_t, uint8_t, float& r) {
    if (idle == 0) return false;
    float d = freq - orig_freq;
    r = idle + (fabsf(d) < 0.15f ? 14.0f : fabsf(d - 0.8f) < 0.15f ? 22.0f : 0.0f);
    return true;
  }
  uint32_t getPacketsRecvErrors() const { return 4; }
  uint32_t getTxRepairs() const { return 0; }
  uint16_t getLastDeviceErrors() const { return 0; }
  int getNoiseFloor() const { return -112; }
};

class SimClock : public mesh::RTCClock {
public:
  uint32_t base = 0;   // epoch at sim_millis == 0, 0 = not set
  uint32_t getCurrentTime() override { return base ? base + (uint32_t)(millis() / 1000) : 1715770351UL + millis() / 1000; }
  void setCurrentTime(uint32_t t) override { base = t - millis() / 1000; }
};

extern SimBoard board;
extern SimRadio radio_driver;
extern SimClock rtc_clock;
extern SensorManager sensors;
extern SimButton user_btn;
extern SimButton encoder_btn;
extern SimRotary sim_rotary;
extern RotaryInput& rotary_input;
