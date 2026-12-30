// SPDX-License-Identifier: GPL-3.0-only
#include "VoiceAudio.h"
#include <Wire.h>
#include <driver/i2s.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <target.h>
#include <mbedtls/aes.h>
#include <mbedtls/md.h>
extern "C" {
#include <codec2.h>
}

namespace l2 {
void voiceAes(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
  mbedtls_aes_context c;
  mbedtls_aes_init(&c);
  mbedtls_aes_setkey_enc(&c, key, 128);
  mbedtls_aes_crypt_ecb(&c, MBEDTLS_AES_ENCRYPT, in, out);
  mbedtls_aes_free(&c);
}
void voiceHmac(const uint8_t* key, int key_len, const uint8_t* d, int n, uint8_t out[32]) {
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, key_len, d, n, out);
}
}

static constexpr uint8_t ES8311 = 0x18, ES7243 = 0x14;
static constexpr int PIN_MCLK = 13, PIN_BCLK = 12, PIN_LRCK = 9, PIN_TO_CODEC = 10, PIN_FROM_MIC = 11;
// The ES8311 sits on the second I2C bus. XL9535 IO6 switches the 5 V audio rail: the NS4150 amplifier and the 3.3 V
// of the codec's microphone side both hang on it, so it is on for listening and for talking alike.
static TwoWire& bus = Wire1;
static constexpr i2s_port_t PORT = I2S_NUM_0;
static constexpr int RATE = 16000;          // MCLK = 256 x that; Codec2 gets every second sample
static constexpr int BLOCK = 160;           // samples of 8 kHz handled at once: 20 ms
static constexpr uint32_t STACK = 28 * 1024, STACK_CHIME = 4096;   // Codec2 keeps its spectra on the stack; the notes need none of that

struct Reg { uint8_t r, v; };

bool VoiceAudio::wr(uint8_t a, uint8_t r, uint8_t v) { bus.beginTransmission(a); bus.write(r); bus.write(v); return bus.endTransmission() == 0; }
int VoiceAudio::rd(uint8_t a, uint8_t r) {
  bus.beginTransmission(a); bus.write(r);
  if (bus.endTransmission(false) != 0 || bus.requestFrom(a, (uint8_t)1) != 1) return -1;
  return bus.read();
}

void VoiceAudio::begin(P4Board* board) {
  _board = board;
  _board->expSet(XP_AMP, true); delay(10);
  _es8311 = rd(ES8311, 0xFD) == 0x83 && rd(ES8311, 0xFE) == 0x11;
  _es7243 = false;                                                    // this board has only the ES8311, also for the microphone
  Serial.printf("audio: ES8311 %s, ES7243E %s\n", _es8311 ? "ok" : "not found", _es7243 ? "ok" : "not found");
  _ring = (Frame*)heap_caps_malloc(sizeof(Frame) * RING, MALLOC_CAP_SPIRAM);
  if (!_ring) _es8311 = _es7243 = false;
  sleepCodecs();
  _board->expSet(XP_AMP, false);
}

// The register values come from Espressif's drivers (esp-bsp es8311, esp-adf es7243e; Apache 2.0): slave, I2S,
// 16 bit, 16 kHz from an MCLK of 4.096 MHz.
bool VoiceAudio::startCodecs(bool mic) {
  bool ok = true;
  if (_es8311) {
    ok &= wr(ES8311, 0x00, 0x1F); delay(20); ok &= wr(ES8311, 0x00, 0x00); ok &= wr(ES8311, 0x00, 0x80);
    static const Reg R[] = {{0x01, 0x3F}, {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x10}, {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF}, {0x09, 0x0C},
                            {0x0D, 0x01}, {0x0E, 0x02}, {0x12, 0x00}, {0x13, 0x10}, {0x1C, 0x6A}, {0x37, 0x08}, {0x14, 0x1A}, {0x17, 0xC8}};
    for (auto& x : R) ok &= wr(ES8311, x.r, x.v);
    ok &= wr(ES8311, 0x0A, _es7243 || !mic ? 0x4C : 0x0C);   // bit 6: its microphone output is off, the pin belongs to the ES7243E
    ok &= wr(ES8311, 0x32, mic ? 0 : gain());
  }
  if (_es7243 && mic) {
    static const Reg R[] = {{0x01, 0x3A}, {0x00, 0x80}, {0xF9, 0x00}, {0x04, 0x02}, {0x04, 0x01}, {0xF9, 0x01}, {0x00, 0x1E}, {0x01, 0x00}, {0x02, 0x00}, {0x03, 0x20}, {0x04, 0x01},
      {0x0D, 0x00}, {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF}, {0x09, 0xCA}, {0x0A, 0x85}, {0x0B, 0x00}, {0x0E, 0xBF}, {0x0F, 0x80}, {0x14, 0x0C}, {0x15, 0x0C}, {0x17, 0x02},
      {0x18, 0x26}, {0x19, 0x77}, {0x1A, 0xF4}, {0x1B, 0x66}, {0x1C, 0x44}, {0x1E, 0x00}, {0x1F, 0x0C}, {0x20, 0x1A}, {0x21, 0x1A}, {0x00, 0x80}, {0x01, 0x3A}, {0x16, 0x3F}, {0x16, 0x00},
      {0xF9, 0x00}, {0x04, 0x01}, {0x17, 0x01}, {0x20, 0x1A}, {0x21, 0x1A}, {0x00, 0x80}, {0x01, 0x3A}, {0x16, 0x3F}, {0x16, 0x00}};
    for (auto& x : R) ok &= wr(ES7243, x.r, x.v);
  }
  return ok;
}
void VoiceAudio::sleepCodecs() {
  static const Reg A[] = {{0x32, 0x00}, {0x17, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x14, 0x00}, {0x0D, 0xFA}, {0x15, 0x00}, {0x02, 0x10}, {0x00, 0x00}, {0x00, 0x1F}, {0x01, 0x30}, {0x01, 0x00}, {0x45, 0x00}, {0x0D, 0xFC}, {0x02, 0x00}};
  static const Reg B[] = {{0x04, 0x02}, {0x04, 0x01}, {0xF7, 0x30}, {0xF9, 0x01}, {0x16, 0xFF}, {0x17, 0x00}, {0x01, 0x38}, {0x20, 0x00}, {0x21, 0x00}, {0x00, 0x00}, {0x00, 0x1E}, {0x01, 0x30}, {0x01, 0x00}};
  if (_es8311) for (auto& x : A) wr(ES8311, x.r, x.v);
  if (_es7243) for (auto& x : B) wr(ES7243, x.r, x.v);
}

void VoiceAudio::volume(int percent) {
  if (percent == _volume) return;
  _volume = percent;
  if (!_running || _mic_job || !_es8311) return;
  wr(ES8311, 0x32, gain());
}

bool VoiceAudio::start(int mode, bool mic, int tune) {
  if (_running || !present() || (!mic && !_es8311)) return false;
  const l2::VoiceMode& m = l2::voiceMode(mode);
  _mode = mode; _codec = m.codec; _frame_ms = m.frame_ms; _mic_job = mic; _tune = tune;
  _in = _out = 0; _level = 0; _slowest_us = 0;
  _stop_mic = _quit = _sounding = false; _mic_done = !mic;
  i2s_config_t c = {};
  c.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_RX);
  c.sample_rate = RATE;
  c.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  c.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  c.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  c.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  c.dma_buf_count = 8; c.dma_buf_len = 160;   // 80 ms: longer than any frame takes
  c.tx_desc_auto_clear = true;
  c.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  _board->expSet(XP_AMP, true); delay(5);
  if (i2s_driver_install(PORT, &c, 0, nullptr) != ESP_OK) { _board->expSet(XP_AMP, false); return false; }
  i2s_pin_config_t p = {};
  p.mck_io_num = PIN_MCLK; p.bck_io_num = PIN_BCLK; p.ws_io_num = PIN_LRCK; p.data_out_num = PIN_TO_CODEC; p.data_in_num = PIN_FROM_MIC;
  bool ok = i2s_set_pin(PORT, &p) == ESP_OK;
  i2s_zero_dma_buffer(PORT);
  ok = ok && startCodecs(mic);   // with the clocks already running
  _running = true;
  if (ok) { _task_on = true; ok = xTaskCreatePinnedToCore(task, "voice", tune >= 0 ? STACK_CHIME : STACK, this, 6, nullptr, 0) == pdPASS; if (!ok) _task_on = false; }
  if (!ok) stop();
  return ok;
}
void VoiceAudio::stop() {
  if (!_running) return;
  _quit = _stop_mic = true;
  while (_task_on) delay(2);
  _worst_us = worstFrameUs();
  sleepCodecs();                         // while the codec still has its power, as begin() in reverse
  _board->expSet(XP_AMP, false);
  i2s_driver_uninstall(PORT);
  _running = _self = _again = false; _mic_done = true; _sounding = false; _level = 0;
}

// start() empties the ring, but the frames are still in it
bool VoiceAudio::playBack(int mode) {
  uint32_t n = _in < RING ? _in : RING;
  stop();
  if (!n || !start(mode, false)) return false;
  _self = true;
  __sync_synchronize();
  _in = n;
  return true;
}
void VoiceAudio::keep() {
  uint32_t n = _in < RING ? _in : RING;
  if (!_running || _mic_job || !n) return;
  if (!_kept) _kept = (Frame*)heap_caps_malloc(sizeof(Frame) * RING, MALLOC_CAP_SPIRAM);
  if (!_kept) return;
  memcpy(_kept, _ring, sizeof(Frame) * n);
  _kept_n = n; _kept_mode = _mode;
}
bool VoiceAudio::replay() {
  if (!_kept_n) return false;
  endChime();
  if (!start(_kept_mode, false)) return false;
  memcpy(_ring, _kept, sizeof(Frame) * _kept_n);
  _self = _again = true;
  __sync_synchronize();
  _in = _kept_n;
  return true;
}

bool VoiceAudio::take(uint8_t f[l2::VOICE_FRAME]) {
  if (_in == _out) return false;
  __sync_synchronize();
  memcpy(f, _ring[_out % RING].d, l2::VOICE_FRAME);
  __sync_synchronize();
  _out = _out + 1;
  return true;
}
void VoiceAudio::play(const uint8_t* f) {
  if (_in - _out >= RING) return;
  Frame& x = _ring[_in % RING];
  x.lost = !f;
  if (f) memcpy(x.d, f, l2::VOICE_FRAME);
  __sync_synchronize();
  _in = _in + 1;
}

void VoiceAudio::task(void* arg) {
  VoiceAudio* a = (VoiceAudio*)arg;
  if (a->_tune >= 0) a->ring();
  CODEC2* c = a->_tune >= 0 ? nullptr : codec2_create(a->_codec);
  if (c) { if (a->_mic_job) a->record(c); else a->playback(c); codec2_destroy(c); }
  a->_mic_done = true; a->_sounding = false;
  __sync_synchronize();
  a->_task_on = false;
  vTaskDelete(nullptr);
}

// half band low pass, for one of two samples left out or put in
static const float* halfBand(int taps) {
  static float h[32];
  if (h[taps / 2] == 0) {
    float sum = 0;
    for (int i = 0; i < taps; i++) {
      float x = i - taps / 2, w = 0.54f - 0.46f * cosf(2 * (float)M_PI * i / (taps - 1));
      h[i] = (x == 0 ? 0.45f : sinf(0.45f * (float)M_PI * x) / ((float)M_PI * x)) * w;
      sum += h[i];
    }
    for (int i = 0; i < taps; i++) h[i] /= sum;
  }
  return h;
}

void VoiceAudio::measure(const int16_t* s, int n) {   // the loudest sample, in dB: -42 dB is 0, full scale is 100
  int peak = 1;
  for (int i = 0; i < n; i++) if (abs(s[i]) > peak) peak = abs(s[i]);
  int v = (int)((20 * log10f(peak / 32768.f) + 42) * 100 / 42);
  _level = v < 0 ? 0 : v > 100 ? 100 : v;
}

// two soft notes; the last one fades out before the amplifier goes off
void VoiceAudio::ring() {
  static const uint16_t N[4][2] = {{784, 1047}, {1047, 0}, {330, 0}, {1319, 1319}};
  int16_t raw[BLOCK * 2];
  size_t put;
  float ph = 0;
  const int note = RATE * 11 / 100;
  for (int n = 0; n < 3 && !_quit; n++) {   // the third is silence: what the DMA still holds
    float f = n < 2 ? N[_tune & 3][n] : 0;
    for (int i = 0; i < note && !_quit; i += BLOCK) {
      for (int k = 0; k < BLOCK; k++) {
        float t = (float)(i + k) / note, e = t < .05f ? t / .05f : (1 - t) * (1 - t);
        ph += 2 * (float)M_PI * f / RATE; if (ph > 2 * (float)M_PI) ph -= 2 * (float)M_PI;
        raw[2 * k] = raw[2 * k + 1] = f ? (int16_t)(9000 * e * sinf(ph)) : 0;
      }
      i2s_write(PORT, raw, sizeof(raw), &put, pdMS_TO_TICKS(500));
    }
  }
}

void VoiceAudio::record(CODEC2* c) {
  const float* h = halfBand(TAPS);
  int16_t raw[BLOCK * 4], pcm[320];
  float hist[TAPS + BLOCK * 2] = {0};
  float dc_x = 0, dc_y = 0, gain = 4;
  int have = 0, need = codec2_samples_per_frame(c), total = 0;
  size_t got;
  for (int i = 0; i < 4 && !_quit; i++) i2s_read(PORT, raw, sizeof(raw), &got, pdMS_TO_TICKS(100));   // the converter settles, 80 ms
  while (!_quit) {
    bool last = _stop_mic || total >= (int)_max_ms * 8;
    if (i2s_read(PORT, raw, sizeof(raw), &got, pdMS_TO_TICKS(200)) != ESP_OK || got != sizeof(raw)) break;
    memmove(hist, hist + BLOCK * 2, TAPS * sizeof(float));
    for (int i = 0; i < BLOCK * 2; i++) hist[TAPS + i] = raw[2 * i] + raw[2 * i + 1];   // the microphone may be on either channel
    float peak = 0, out[BLOCK];
    for (int i = 0; i < BLOCK; i++) {
      float x = 0;
      for (int k = 0; k < TAPS; k++) x += hist[2 * i + 1 + k] * h[k];
      dc_y = x - dc_x + 0.97f * dc_y; dc_x = x;   // nothing under about 40 Hz
      out[i] = dc_y;
      if (fabsf(dc_y) > peak) peak = fabsf(dc_y);
    }
    // the same loudness from near and far; silence is not pulled up
    float want = peak > 300 ? 14000 / peak : gain;
    want = want > 12 ? 12 : want < 0.3f ? 0.3f : want;
    gain += (want - gain) * (want < gain ? 0.5f : 0.05f);
    for (int i = 0; i < BLOCK; i++) { float v = out[i] * gain; pcm[have + i] = v > 32000 ? 32000 : v < -32000 ? -32000 : (int16_t)v; }
    measure(pcm + have, BLOCK);
    have += BLOCK; total += BLOCK;
    if (last && have < need) { memset(pcm + have, 0, (need - have) * 2); have = need; }
    if (have >= need) {
      uint32_t t = micros();
      uint8_t f[l2::VOICE_FRAME];
      codec2_encode(c, f, pcm);
      t = micros() - t;
      if (t > _slowest_us) _slowest_us = t;
      play(f);
      have = 0;
    }
    if (last) break;
  }
  _level = 0;
}

void VoiceAudio::playback(CODEC2* c) {
  const float* h = halfBand(TAPS);
  int n = codec2_samples_per_frame(c);
  int16_t pcm[320], raw[320 * 4];
  float hist[TAPS + 320 * 2] = {0};
  uint32_t first = 0;
  const uint32_t ahead = 600 / _frame_ms;   // this much in store before it starts, so that a late packet is not heard
  bool on = false;
  int tail = 0;
  while (!_quit) {
    uint32_t store = _in - _out;
    if (!on && store) { if (!first) first = millis() | 1; if (store >= ahead || millis() - first > 800) on = true; }
    if (on && !store) { on = false; first = 0; }
    if (on) tail = 100 / _frame_ms + 1; else if (tail) tail--;   // what is still in the DMA buffers
    _sounding = on || tail;
    memset(pcm, 0, sizeof(pcm));
    if (on) {
      __sync_synchronize();
      Frame f = _ring[_out % RING];
      if (!f.lost) { uint32_t t = micros(); codec2_decode(c, pcm, f.d); t = micros() - t; if (t > _slowest_us) _slowest_us = t; }
      __sync_synchronize();
      _out = _out + 1;
    }
    measure(pcm, n);
    memmove(hist, hist + n * 2, TAPS * sizeof(float));
    for (int i = 0; i < n; i++) { hist[TAPS + 2 * i] = pcm[i]; hist[TAPS + 2 * i + 1] = 0; }
    for (int i = 0; i < n * 2; i++) {
      float x = 0;
      for (int k = 0; k < TAPS; k++) x += hist[i + 1 + k] * h[k];
      x *= 2;
      raw[2 * i] = raw[2 * i + 1] = x > 32000 ? 32000 : x < -32000 ? -32000 : (int16_t)x;
    }
    size_t put;
    i2s_write(PORT, raw, n * 8, &put, pdMS_TO_TICKS(500));   // waits for the buffers: this sets the pace
  }
}
