#pragma once

// The rescue firmware (tools/rescue_select.py) is built without TinyUSB (28 KB): there is no USB serial port,
// so `Serial` becomes this stream that drops what is written and never has anything to read. Every C++ file
// gets this header with -include.
#if defined(__cplusplus) && defined(RESCUE_FIRMWARE) && !defined(USE_TINYUSB)
  #include <Stream.h>

  class RescueNullSerial : public Stream {
  public:
    void begin(unsigned long) { }
    void end() { }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override { }
    size_t write(uint8_t) override { return 1; }
    size_t write(const uint8_t*, size_t n) override { return n; }
    using Print::write;
    operator bool() const { return false; }
  };

  extern RescueNullSerial RescueSerial;
  #define Serial RescueSerial
#endif
