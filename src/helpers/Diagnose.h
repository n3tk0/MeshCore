#pragma once

#include <stdint.h>
#include <stddef.h>

// `diagnose`: a measuring run that tells a person (or the app) why a node hears or reaches badly.
// One engine for repeater, room server and companion; each MyMesh gives it a DiagnoseHost.
// Non-blocking: loop() does a little each time and never waits. Everything lives in RAM until the
// run is done, then the result text is saved (/diag_last). The A/B tests of a full run change agc or
// rxgain in RAM only (never saved) and put them back on every way out: end, stop, abort.
// Result: "k=v k=v ..." (keys in docs/cli_commands.md), read in pages of at most DIAG_PAGE_MAX chars.

#define DIAG_PAGE_MAX      150     // a reply: "d<page>/<pages>|" + as many whole "k=v" as fit
#define DIAG_RESULT_MAX    640     // the result text (the longest seen is about 560)
#define DIAG_NB_MAX        12      // neighbours kept for the median and the trace step
#define DIAG_FILE          "/diag_last"

struct DiagNeighbour {
  uint8_t hash;       // first byte of its key (a trace is routed by it)
  int8_t snr_x4;      // how we heard it
  uint32_t age_s;     // since it was heard
};

class DiagnoseHost {
public:
  virtual ~DiagnoseHost() { }

  virtual uint32_t nowMs() = 0;                            // millis()
  // radio
  virtual bool idleRssi(float& dbm) = 0;                   // false while receiving, transmitting or not in RX
  virtual int noiseFloor() = 0;
  virtual uint32_t rxOk() = 0;
  virtual uint32_t rxErrors() = 0;                         // CRC errors
  virtual uint32_t dups() = 0;                             // flood + direct
  virtual uint32_t txCount() = 0;
  virtual bool transmitting() = 0;
  virtual uint16_t deviceErrors() = 0;
  virtual uint32_t txRepairs() = 0;                        // 0 when the radio has no such thing
#if !defined(STM32_PLATFORM)                               // (there the radio is in the same chip)
  virtual int busyLine() { return -1; }                    // the radio's BUSY line: 1 works, 0 does not, -1 not checked
#endif
  virtual int txPowerDbm() = 0;
  virtual bool rxGainSupported() = 0;
  virtual bool rxGain() = 0;
  virtual void setRxGainTemp(bool on) = 0;                 // RAM and radio only, never saved
  virtual uint16_t agcSecs() = 0;
  virtual void setAgcTemp(uint16_t secs) = 0;              // RAM only
  virtual int intThresh() = 0;
  // power
  virtual uint16_t battMv() = 0;                           // 0 = unknown
  // mesh
  virtual bool sendZeroHopAdvert() = 0;
  // repeaters heard directly in the last max_age_s: fills at most max (any order); returns how many there are
  virtual int neighbours(DiagNeighbour* out, int max, uint32_t max_age_s) = 0;
  virtual bool sendTrace1(uint8_t hash, uint32_t& tag) = 0;   // zero-hop trace to that neighbour
  virtual bool airtimeLow() = 0;                           // the duty cycle budget is nearly used up
  // system
  virtual const char* resetReason() = 0;                   // short, no spaces
  virtual bool clockValid() = 0;
  virtual uint32_t unixTime() = 0;
  virtual int fsFreeKb() = 0;                              // -1 unknown
  virtual uint32_t uptimeS() = 0;
  virtual void extraStatus(char* out, int max) = 0;        // "i2c:ok,qspi:ok,..." (empty = none)
  virtual bool busyForDiag() = 0;                          // OTA or a temporary radio setting: no run now
  // persistence: DIAG_FILE, written so that a reset in between leaves the old file or none
  virtual void saveResult(const char* text) = 0;
  virtual bool loadResult(char* out, int max) = 0;
};

// keeps the best (strongest) max of the neighbours offered one by one, strongest first; `kept` counts those kept
inline void diagOfferNeighbour(DiagNeighbour* out, int& kept, int max, const DiagNeighbour& e) {
  int pos = kept;
  if (kept < max) kept++;
  else if (e.snr_x4 <= out[max - 1].snr_x4) return;
  else pos = max - 1;
  while (pos > 0 && out[pos - 1].snr_x4 < e.snr_x4) { out[pos] = out[pos - 1]; pos--; }
  out[pos] = e;
}

enum DiagState : uint8_t { DIAG_IDLE, DIAG_RUN, DIAG_DONE, DIAG_STOPPED };

class DiagnoseRunner {
public:
  explicit DiagnoseRunner(DiagnoseHost& host);

  bool start(bool full, bool trace = false);   // trace: the quick steps and the trace step (no A/B). false: already running, or not now (host busy)
  void stop();                    // also what a guard does; settings are back when it returns
  void loop();
  // the answer to a trace sent by sendTrace1(); true = it was ours (not for the app)
  bool onTraceResult(uint32_t tag, int8_t there_x4, int8_t back_x4);
  // "diagnose ..." (true, reply filled). Any other `set ...` or `tempradio` first stops a run: the
  // test value must never be saved by that command's savePrefs(). Returns false for other commands.
  bool handleCli(const char* cmd, char* reply);
  // prefs are about to be saved by something else (app, UI): a test value in them must not go along
  void onPrefsSave() { if (_changed) stop(); }

  // status, for the UI and the CLI
  DiagState state();              // reads the stored result on first use
  bool isFull() const { return _full; }
  bool isTrace() const { return _trace; }
  const char* modeName() const;         // quick | full | trace
  uint8_t stepNo() const;
  uint8_t stepCount() const { return _full ? 8 : (_trace ? 7 : 6); }
  const char* stepName() const;
  uint16_t stepSecsLeft() const;
  uint8_t progressPercent();            // 0..99 while running, 100 with a result (also one stored before a restart)
  // the result (the last stored one when no run is under way)
  bool hasResult();
  bool getKey(const char* key, char* out, int max);
  long keyInt(const char* key, long def);
  bool hasFlag(const char* flag);       // in w=
  int warnCount();
  int pageCount();
  bool page(int n, char* out, int max);   // n = 1...

private:
  enum Step : uint8_t { S_SNAP, S_POWER, S_CHIP, S_NOISE, S_NBR, S_EXTRA, S_TRACE, S_AB_A, S_AB_B, S_END };
  struct Sampler { uint32_t next; int32_t sum; int16_t lo, hi; uint16_t n; };
  struct Arm { int16_t val; uint32_t rx, ce; int16_t nfa; bool ok; };
  struct Trace { uint8_t hash; bool ok; int8_t there, back; };

  DiagnoseHost& _h;
  DiagState _state;
  bool _full, _trace;
  Step _step;
  uint32_t _t0, _end;                   // millis: the step began, its deadline
  char _buf[DIAG_RESULT_MAX];
  uint16_t _len;
  bool _buf_ok;                         // _buf holds a finished result (stored or fresh)
  bool _load_tried;
  // power step
  uint32_t _tx0;
  uint16_t _bm, _min_mv;
  bool _saw_tx;
  // noise / arms
  Sampler _smp;
  uint32_t _rx0, _ce0, _dup0;
  // neighbours and traces
  DiagNeighbour _nb[DIAG_NB_MAX];
  uint8_t _nb_n;
  int _nb_total;
  Trace _tr[3];
  uint8_t _tr_n, _tr_i;
  bool _tr_wait;
  uint32_t _tr_tag;
  // A/B tests: kind 0 = agc, 1 = rxgain; arm A keeps the setting, arm B changes it
  uint8_t _kind;
  bool _changed;                        // the setting is not the user's now
  uint16_t _orig, _alt;
  Arm _ab[2][2];                        // [kind][arm]
  // numbers the verdict needs
  struct Vals {
    bool have_nfa, have_sag, brownout, have_med;
    int16_t nfa, sag, med;
    uint32_t txr;
    uint16_t de;
    bool busy_bad;
    int nb;
  } _v;

  void add(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
  Step afterTrace() const;
  void enter(Step s);
  void arm();
  void abSet(uint16_t v);
  void endAB();
  void finish();
  void restoreAll();
  void startSampler(Sampler& s, uint32_t now);
  void sample(Sampler& s, uint32_t now);
  int samplerAvg(const Sampler& s, bool& ok) const;
  void endArm(Arm& a, uint16_t val);
  void nextTrace();
  void endTraces();
  const char* findKey(const char* key, int* len);
  void ensureLoaded();
  bool statusReply(char* reply);
  void ageText(char* out, int max);
};
