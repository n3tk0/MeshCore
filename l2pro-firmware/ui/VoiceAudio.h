// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Microphone and speaker of the L2 Pro with Codec2 in between: I2S at 16 kHz, Codec2 at 8 kHz, on its own task.
// The speaker's codec is an ES8311; the microphone hangs on an ES7243E where there is one, else on the ES8311.
#include <Arduino.h>
#include "../core/Voice.h"

class L2ProBoard;
struct CODEC2;

class VoiceAudio : public l2::VoiceSound {
  static constexpr int RING = 4096;                 // frames: more than the longest call
  static constexpr int TAPS = 23;
  struct Frame { uint8_t d[l2::VOICE_FRAME]; uint8_t lost; };
  L2ProBoard* _board = nullptr;
  bool _es8311 = false, _es7243 = false, _running = false;
  bool _mic_job = false; int _tune = -1;            // >= 0: a short signal instead of speech
  int _codec = 0, _frame_ms = 40, _volume = 60;
  uint32_t _max_ms = l2::VOICE_MAX_MS;              // the recording ends by itself
  Frame* _ring = nullptr;                           // one writer, one reader
  volatile uint32_t _in = 0, _out = 0;
  volatile bool _stop_mic = false, _mic_done = true, _quit = false, _task_on = false, _sounding = false;
  volatile int _level = 0;
  volatile uint32_t _slowest_us = 0; uint32_t _worst_us = 0;

  bool wr(uint8_t addr, uint8_t reg, uint8_t v);
  int rd(uint8_t addr, uint8_t reg);
  uint8_t gain() const { return _volume ? 0xBF - (100 - _volume) * 48 / 100 : 0; }     // 0xBF = 0 dB, half a dB a step
  bool startCodecs(bool mic);
  void sleepCodecs();
  bool start(int mode, bool mic, int tune = -1);
  static void task(void* self);
  void ring();
  void record(CODEC2* c);
  void playback(CODEC2* c);
  bool _self = false, _again = false;               // for ourselves, not a call: the echo or the last voice once more
  Frame* _kept = nullptr; uint32_t _kept_n = 0; int _kept_mode = 0, _mode = 0;
  void endChime() { if (_running && (_tune >= 0 || _self)) stop(); }
  void measure(const int16_t* s, int n);
public:
  void begin(L2ProBoard* board);                    // finds the chips and puts them to sleep
  bool present() const { return _es8311 || _es7243; }
  void volume(int percent);                         // also of what is playing now
  bool speaker() const { return _es8311; }
  bool startMic(int mode, uint32_t max_ms, bool self = false) { endChime(); _max_ms = max_ms; bool ok = start(mode, true); if (ok) _self = self; return ok; }
  bool startSpeaker(int mode) { endChime(); return start(mode, false); }
  void chime(int kind) { if (_volume) start(0, false, kind); }   // 0 a message, 1 good, 2 bad, 3 a turn; loop() ends it
  void loop() { if (_running && !_task_on && _tune >= 0) stop(); else if (_running && _self && !_mic_job && !playing()) stop(); }
  bool playBack(int mode);                          // what the microphone has just recorded
  void keep();                                      // before stop(): the voice that was received stays for replay()
  int kept() const { return _kept_n ? (int)((_kept_n * l2::voiceMode(_kept_mode).frame_ms + 500) / 1000) : 0; }   // seconds
  bool replay();
  bool replaying() const { return _running && _again; }
  void endSelf() { if (_running && _self) stop(); }
  bool busy() const { return _running; }
  void stopMic() { _stop_mic = true; }
  void stop();
  int level() const { return _level; }              // 0..100
  uint32_t slowestFrameUs() const { return _slowest_us; }      // of the last call
  uint32_t worstFrameUs() const { return _worst_us > _slowest_us ? _worst_us : _slowest_us; }
  const char* micName() const { return _es7243 ? "ES7243E" : _es8311 ? "ES8311" : "none"; }

  // l2::VoiceSound
  int recorded() override { return _in - _out; }
  bool recording() override { return !_mic_done; }
  bool take(uint8_t frame[l2::VOICE_FRAME]) override;
  void play(const uint8_t* frame) override;
  bool playing() override { return _task_on && (_in != _out || _sounding); }   // a task that could not start plays nothing
};
