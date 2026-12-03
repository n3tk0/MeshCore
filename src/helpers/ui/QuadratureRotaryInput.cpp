#include "QuadratureRotaryInput.h"

#if defined(ESP32)
  #define QRI_ISR_ATTR  IRAM_ATTR
  #define QRI_ISR_DATA  DRAM_ATTR
#else
  #define QRI_ISR_ATTR
  #define QRI_ISR_DATA
#endif

#define QRI_MAX_PENDING  8   // steps queued beyond this are dropped

// Short main-loop sections that read or reset what the edge interrupt writes. On nRF52 only the
// GPIOTE interrupt is held off (the SoftDevice's radio interrupts keep running), so an edge that comes
// meanwhile is latched and handled right after, not lost: losing one would put the Gray-code decoder
// one transition behind and cost a step. Elsewhere _probing makes handleEdge() skip it (rare: these
// sections last a few microseconds).
#if defined(NRF52_PLATFORM)
  #define QRI_EDGES_HOLD()     NVIC_DisableIRQ(GPIOTE_IRQn)
  #define QRI_EDGES_RELEASE()  NVIC_EnableIRQ(GPIOTE_IRQn)
#else
  #define QRI_EDGES_HOLD()     (_probing = true)
  #define QRI_EDGES_RELEASE()  (_probing = false)
#endif

QuadratureRotaryInput* QuadratureRotaryInput::_instance = nullptr;

// indexed by (prev_state << 2) | new_state, state = (A << 1) | B
// +1 / -1 for a valid Gray-code step, 0 for no change or an invalid (bounced) jump
static const int8_t QRI_ISR_DATA QRI_TRANSITIONS[16] = {
   0, -1,  1,  0,
   1,  0,  0, -1,
  -1,  0,  0,  1,
   0,  1, -1,  0
};

bool QuadratureRotaryInput::begin() {
  if (_ready) return true;
  if (_pin_a < 0 || _pin_b < 0) return false;

  pinMode(_pin_a, INPUT_PULLUP);
  pinMode(_pin_b, INPUT_PULLUP);
  delay(1);

  _state = readState();
  _accum = 0;
  _buttons.reset();
  _fwd_seen = _fwd_count;
  _back_seen = _back_count;
  _instance = this;
  if ((RotaryInputMode)_mode != RotaryInputMode::FiveWay) attachEdges();

  _ready = true;
  return true;
}

void QuadratureRotaryInput::attachEdges() {
  if (_edges) return;
  attachInterrupt(digitalPinToInterrupt(_pin_a), onEdge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(_pin_b), onEdge, CHANGE);
  _edges = true;
}

void QuadratureRotaryInput::detachEdges() {
  if (!_edges) return;
  detachInterrupt(digitalPinToInterrupt(_pin_a));
  detachInterrupt(digitalPinToInterrupt(_pin_b));
  _edges = false;
}

// How long a pin needs to settle after its pull changes: the internal pull is ~13 kOhm, the joystick's
// resistor 1 kOhm, and the pin plus a few cm of wire is some 10-50 pF (time constant well under 1 us).
// 10 us is several times that and costs 40 us a sample of both pins.
#define QRI_SETTLE_US 10

int8_t QuadratureRotaryInput::triState(int8_t pin) {
  pinMode(pin, INPUT_PULLUP);
  delayMicroseconds(QRI_SETTLE_US);
  bool up = digitalRead(pin);
  pinMode(pin, INPUT_PULLDOWN);
  delayMicroseconds(QRI_SETTLE_US);
  bool down = digitalRead(pin);
  pinMode(pin, INPUT_PULLUP);   // back to the encoder's resting state at once
  return (up && down) ? 1 : (!up && !down) ? -1 : 0;
}

void QuadratureRotaryInput::enterFiveWay() {
  _probing = true;
  detachEdges();   // the probes would toggle the pins under the encoder decoder
  _mode = (uint8_t)RotaryInputMode::FiveWay;
  _buttons.reset();
  _accum = 0;
  _fwd_seen = _fwd_count;
  _back_seen = _back_count;
  _ax[0] = Axis();
  _ax[1] = Axis();
  _sample_ms = 0;
  _probing = false;
}

QRI_ISR_ATTR uint8_t QuadratureRotaryInput::readState() const {
  return (digitalRead(_pin_a) ? 0x02 : 0) | (digitalRead(_pin_b) ? 0x01 : 0);
}

QRI_ISR_ATTR void QuadratureRotaryInput::onEdge() {
  if (_instance) _instance->handleEdge();
}

QRI_ISR_ATTR void QuadratureRotaryInput::handleEdge() {
  if (_probing) return;
  _last_edge = millis();
  uint8_t s = readState();
  int8_t acc = _accum + QRI_TRANSITIONS[(_state << 2) | s];
  _state = s;
  _buttons.onEdge(s);

  int8_t step = 0;
  // rest positions: 11 for full-step encoders, 11 and 00 for half-step (2 transitions per detent)
  bool detent = (s == 0x03) || (_steps_per_detent == 2 && s == 0x00);
  if (detent) {
    // emit if we moved at least half a detent, then resync
    if (acc >= (int8_t)(_steps_per_detent / 2) && acc > 0) step = 1;
    else if (acc <= -(int8_t)(_steps_per_detent / 2) && acc < 0) step = -1;
    acc = 0;
  } else if (acc >= (int8_t)_steps_per_detent) {
    step = 1;
    acc -= _steps_per_detent;
  } else if (acc <= -(int8_t)_steps_per_detent) {
    step = -1;
    acc += _steps_per_detent;
  }
  _accum = acc;

  if (step > 0) _fwd_count++;
  else if (step < 0) _back_count++;
}

void QuadratureRotaryInput::end() {
  if (!_ready) return;
  detachEdges();
#ifdef NRF52_PLATFORM
  // disconnect the input buffers: a floating input with the buffer on can draw current in system off
  nrf_gpio_cfg_default(g_ADigitalPinMap[_pin_a]);
  nrf_gpio_cfg_default(g_ADigitalPinMap[_pin_b]);
#else
  pinMode(_pin_a, INPUT);
  pinMode(_pin_b, INPUT);
#endif
  _ready = false;
}

void QuadratureRotaryInput::setMode(RotaryInputMode mode) {
  if (mode == RotaryInputMode::FiveWay) { enterFiveWay(); return; }
  QRI_EDGES_HOLD();
  _mode = (uint8_t)mode;
  _buttons.reset();
  _accum = 0;
  _fwd_seen = _fwd_count;
  _back_seen = _back_count;
  QRI_EDGES_RELEASE();
  if (_ready) attachEdges();
}

uint8_t QuadratureRotaryInput::directions() {
  if ((RotaryInputMode)_mode != RotaryInputMode::FiveWay) return 0;
  int8_t v = _swap ? _ax[1].stable : _ax[0].stable;   // +1 up, -1 down
  int8_t h = _swap ? _ax[0].stable : _ax[1].stable;   // +1 right, -1 left
  if (_rev_ud) v = -v;
  if (_rev_lr) h = -h;
  return (v > 0 ? DIR_UP : 0) | (v < 0 ? DIR_DOWN : 0) | (h > 0 ? DIR_RIGHT : 0) | (h < 0 ? DIR_LEFT : 0);
}

RotaryInputEvent QuadratureRotaryInput::poll() {
  if (!_ready) {
    begin();
    return RotaryInputEvent::None;
  }

  RotaryInputMode mode = (RotaryInputMode)_mode;
  uint32_t now = millis();

  if (mode == RotaryInputMode::FiveWay) {
    // every 5 ms; a state counts after 3 equal samples in a row (contact bounce)
    if (now - _sample_ms >= 5) {
      _sample_ms = now;
      const int8_t pins[2] = { _pin_a, _pin_b };
      for (int i = 0; i < 2; i++) {
        int8_t r = triState(pins[i]);
        Axis& a = _ax[i];
        if (r == a.cand) { if (a.n < 255) a.n++; } else { a.cand = r; a.n = 1; }
        if (a.n >= 3) a.stable = a.cand;
      }
    }
    return RotaryInputEvent::None;
  }

  // Encoder / Buttons / Detect: look for a pin driven to 3.3 V now and then, which neither an encoder
  // nor GND push buttons ever do. Only while both pins rest high and no edge came for 30 ms, with
  // _probing set so the ~40 us pull-down dip is ignored by handleEdge() without masking BLE radio IRQs.
  // Two probes in a row (~200 ms of holding up or right) switch over to FiveWay.
  if (now - _probe_ms >= 100) {
    _probe_ms = now;
    if (readState() == 0x03 && now - _last_edge >= 30) {
      _probing = true;
      int8_t a = triState(_pin_a), b = triState(_pin_b);
      delayMicroseconds(QRI_SETTLE_US);
      _state = readState();
      _probing = false;
      if (a > 0 || b > 0) {
        if (++_probe_hits >= 2) { enterFiveWay(); _probe_hits = 0; return RotaryInputEvent::None; }
      } else {
        _probe_hits = 0;
      }
    }
  }

  if (mode == RotaryInputMode::Encoder) {   // buttons after all?
    uint8_t s = readState();
    QRI_EDGES_HOLD();
    int8_t b = _buttons.poll(s, now, false);   // a press that pulled one pin only, on its release
    QRI_EDGES_RELEASE();
    if (b != 0 && _buttons.buttonTap(now)) {   // the second one soon after: buttons after all
      QRI_EDGES_HOLD();
      _mode = (uint8_t)RotaryInputMode::Buttons;
      _buttons.reset();
      _accum = 0;
      _fwd_seen = _fwd_count;
      _back_seen = _back_count;
      QRI_EDGES_RELEASE();
      if (_reverse) b = -b;
      return b > 0 ? RotaryInputEvent::Next : RotaryInputEvent::Prev;
    }
  }
  if (mode != RotaryInputMode::Encoder) {   // Detect or Buttons
    uint8_t s = readState();
    QRI_EDGES_HOLD();
    int8_t b = _buttons.poll(s, now, mode == RotaryInputMode::Buttons);
    QRI_EDGES_RELEASE();
    if (b != 0) {
      _mode = (uint8_t)RotaryInputMode::Buttons;   // a press with one pin low: buttons from now on
      if (_reverse) b = -b;
      return b > 0 ? RotaryInputEvent::Next : RotaryInputEvent::Prev;
    }
  }

  uint8_t fwd = (uint8_t)(_fwd_count - _fwd_seen);
  uint8_t back = (uint8_t)(_back_count - _back_seen);
  if (fwd > QRI_MAX_PENDING) { _fwd_seen += fwd - QRI_MAX_PENDING; fwd = QRI_MAX_PENDING; }
  if (back > QRI_MAX_PENDING) { _back_seen += back - QRI_MAX_PENDING; back = QRI_MAX_PENDING; }

  int8_t dir = 0;
  if (fwd > 0 && fwd >= back) { _fwd_seen++; dir = 1; }
  else if (back > 0) { _back_seen++; dir = -1; }

  if (dir == 0) return RotaryInputEvent::None;
  if (mode == RotaryInputMode::Buttons) {
    // two buttons pressed over each other can look like one step; a second step the same way
    // soon after is an encoder turning (e.g. it was taken for buttons after a half click)
    if (!_buttons.encoderStep(dir, now)) return RotaryInputEvent::None;
    QRI_EDGES_HOLD();
    _mode = (uint8_t)RotaryInputMode::Encoder;
    _buttons.reset();
    QRI_EDGES_RELEASE();
  }
  if (mode == RotaryInputMode::Detect) _mode = (uint8_t)RotaryInputMode::Encoder;   // a full Gray-code step
  if (_reverse) dir = -dir;
  return dir > 0 ? RotaryInputEvent::Next : RotaryInputEvent::Prev;
}
