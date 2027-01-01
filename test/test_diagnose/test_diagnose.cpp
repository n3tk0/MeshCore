#include <gtest/gtest.h>
#include <string>

#include <helpers/Diagnose.h>

// a host with every reading settable, and the clock under the test's control
struct MockHost : DiagnoseHost {
  uint32_t now = 1000;
  float rssi = -110;
  bool idle = true, tx_now = false, busy = false, low_air = false, gain_ok = true, clock_ok = true;
  uint32_t rx = 0, ce = 0, dup = 0, tx = 0, repairs = 0;
  uint16_t dev_err = 0, agc = 0, mv = 4000, tx_mv_drop = 0;
  bool gain = false;
  int nbs = 0;
  DiagNeighbour nb[16];
  uint32_t last_tag = 0;
  int traces = 0, adverts = 0, agc_sets = 0, gain_sets = 0;
  std::string extra = "i2c:ok,ps:normal", saved, rr = "power-on_reset";
  bool have_saved = false;
  int rx_per_s_agc_on = 5, rx_per_s_agc_off = 2;   // what arrives per second, by setting

  uint32_t nowMs() override { return now; }
  bool idleRssi(float& d) override { d = rssi; return idle && !tx_now; }
  int noiseFloor() override { return (int)rssi; }
  uint32_t rxOk() override { return rx; }
  uint32_t rxErrors() override { return ce; }
  uint32_t dups() override { return dup; }
  uint32_t txCount() override { return tx; }
  bool transmitting() override { return tx_now; }
  uint16_t deviceErrors() override { return dev_err; }
  uint32_t txRepairs() override { return repairs; }
  int txPowerDbm() override { return 22; }
  bool rxGainSupported() override { return gain_ok; }
  bool rxGain() override { return gain; }
  void setRxGainTemp(bool on) override { gain = on; gain_sets++; }
  uint16_t agcSecs() override { return agc; }
  void setAgcTemp(uint16_t s) override { agc = s; agc_sets++; }
  int intThresh() override { return 0; }
  int busy_line = -1;
  int busyLine() override { return busy_line; }
  uint16_t battMv() override { return tx_now ? mv - tx_mv_drop : mv; }
  bool sendZeroHopAdvert() override { adverts++; return true; }
  int neighbours(DiagNeighbour* out, int max, uint32_t) override {
    for (int i = 0; i < nbs && i < max; i++) out[i] = nb[i];
    return nbs;
  }
  bool sendTrace1(uint8_t, uint32_t& tag) override { tag = 0x1234 + ++traces; last_tag = tag; return true; }
  bool airtimeLow() override { return low_air; }
  const char* resetReason() override { return rr.c_str(); }
  bool clockValid() override { return clock_ok; }
  uint32_t unixTime() override { return 1800000000u + (now - 1000) / 1000; }
  int fsFreeKb() override { return 120; }
  uint32_t uptimeS() override { return 3600; }
  void extraStatus(char* out, int max) override { snprintf(out, max, "%s", extra.c_str()); }
  bool busyForDiag() override { return busy; }
  void saveResult(const char* t) override { saved = t; have_saved = true; }
  bool loadResult(char* out, int max) override {
    if (!have_saved) return false;
    snprintf(out, max, "%s", saved.c_str());
    return true;
  }

  // one millisecond at a time would be slow: 50 ms steps; the radio counts what the setting lets through
  void run(DiagnoseRunner& r, uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 50) {
      now += 50;
      uint32_t per_s = agc ? rx_per_s_agc_on : rx_per_s_agc_off;
      static uint32_t frac = 0;
      frac += per_s * 50;
      rx += frac / 1000;
      frac %= 1000;
      r.loop();
    }
  }
  void runUntilDone(DiagnoseRunner& r, uint32_t max_ms = 1200000) {
    for (uint32_t t = 0; t < max_ms && r.state() == DIAG_RUN; t += 50) run(r, 50);
  }
};

static std::string cmd(DiagnoseRunner& r, const char* c) {
  char reply[200] = "";
  bool handled = r.handleCli(c, reply);
  return handled ? reply : "(not ours)";
}

TEST(Diagnose, DeadBusyLineIsAFlag) {
  for (int line : { 0, 1 }) {
    MockHost h;
    h.busy_line = line;
    DiagnoseRunner r(h);
    cmd(r, "diagnose start quick");
    h.runUntilDone(r, 200000);
    ASSERT_EQ(r.state(), DIAG_DONE);
    EXPECT_NE(h.saved.find(line ? " txp=22 busy=1 " : " txp=22 busy=0 "), std::string::npos);
    EXPECT_EQ(r.hasFlag("busy"), line == 0);
  }
}

TEST(Diagnose, QuickRunFillsTheResultAndSavesIt) {
  MockHost h;
  DiagnoseRunner r(h);
  EXPECT_EQ(cmd(r, "diagnose"), "idle");
  EXPECT_EQ(cmd(r, "diagnose result"), "Err - no result");
  EXPECT_EQ(cmd(r, "diagnose start quick"), "OK - quick ~80 s");
  EXPECT_EQ(cmd(r, "diagnose start quick"), "Err - running (progress 0%)");
  EXPECT_EQ(cmd(r, "diagnose start full"), "Err - running (progress 0%)");
  h.run(r, 100);
  h.tx_now = true;
  h.tx_mv_drop = 250;
  h.run(r, 200);
  h.tx_now = false;
  h.tx++;
  EXPECT_EQ(r.state(), DIAG_RUN);
  EXPECT_EQ(cmd(r, "diagnose").substr(0, 4), "run ");
  h.runUntilDone(r, 200000);
  ASSERT_EQ(r.state(), DIAG_DONE);
  EXPECT_EQ(h.adverts, 1);
  EXPECT_TRUE(h.have_saved);
  std::string res = h.saved;
  EXPECT_EQ(res.substr(0, 11), "v=1 m=q t=1");
  EXPECT_NE(res.find(" up=3600 rr=power-on_reset clk=1 fs=120"), std::string::npos);
  EXPECT_NE(res.find(" bm=4000 btx=3750 sag=250"), std::string::npos);
  EXPECT_NE(res.find(" de=0 txr=0 txp=22 rxg=0 agc=0 it=0"), std::string::npos);
  EXPECT_NE(res.find(" nfn=-110 nfa=-110 nfx=-110 rx="), std::string::npos);
  EXPECT_NE(res.find(" nb=0"), std::string::npos);
  EXPECT_NE(res.find(" x=i2c:ok,ps:normal"), std::string::npos);
  EXPECT_NE(res.find(" w=antenna"), std::string::npos);   // no neighbour at all
  EXPECT_EQ(res.find("tr="), std::string::npos);          // quick: no trace
  EXPECT_EQ(cmd(r, "diagnose"), "done quick 1w 1m");   // t= is the start of the run, which took 75 s
}

TEST(Diagnose, PagesAreShortAndComplete) {
  MockHost h;
  h.nbs = 5;
  for (int i = 0; i < 5; i++) h.nb[i] = { (uint8_t)(0x10 + i), (int8_t)(-8 * i), 60 };
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(true));
  // answer every trace at once
  for (uint32_t t = 0; t < 1500000 && r.state() == DIAG_RUN; t += 50) {
    h.run(r, 50);
    if (h.last_tag) { uint32_t tg = h.last_tag; h.last_tag = 0; r.onTraceResult(tg, -20, -24); }
  }
  ASSERT_EQ(r.state(), DIAG_DONE);
  int pages = r.pageCount();
  ASSERT_GE(pages, 2);
  std::string joined;
  for (int p = 1; p <= pages; p++) {
    char out[200];
    ASSERT_TRUE(r.page(p, out, sizeof(out)));
    EXPECT_LE(strlen(out), (size_t)DIAG_PAGE_MAX);
    char head[16];
    snprintf(head, sizeof(head), "d%d/%d|", p, pages);
    ASSERT_EQ(strncmp(out, head, strlen(head)), 0) << out;
    if (p > 1) joined += " ";
    joined += out + strlen(head);
  }
  EXPECT_EQ(joined, h.saved);   // nothing lost, nothing cut in the middle of a key
  char none[200];
  EXPECT_FALSE(r.page(pages + 1, none, sizeof(none)));
  EXPECT_EQ(cmd(r, "diagnose result 99"), "Err - bad page");
  std::string p1 = cmd(r, "diagnose result");
  EXPECT_EQ(p1.substr(0, 8), std::string("d1/") + std::to_string(pages) + "|v=1");
  EXPECT_NE(h.saved.find(" tr=10:-20:-24,11:-20:-24,12:-20:-24"), std::string::npos) << h.saved;
}

TEST(Diagnose, ABTestSetsRamOnlyAndRestores) {
  MockHost h;
  h.nbs = 2;
  h.nb[0] = { 0x21, -4, 10 };
  h.nb[1] = { 0x22, -8, 10 };
  h.agc = 0;
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(true));
  bool saw_alt = false, saw_gain_alt = false;
  for (uint32_t t = 0; t < 1500000 && r.state() == DIAG_RUN; t += 50) {
    h.run(r, 50);
    if (h.last_tag) { uint32_t tg = h.last_tag; h.last_tag = 0; r.onTraceResult(tg, -8, -8); }
    if (h.agc == 8) saw_alt = true;
    if (h.gain) saw_gain_alt = true;
  }
  ASSERT_EQ(r.state(), DIAG_DONE);
  EXPECT_TRUE(saw_alt);
  EXPECT_TRUE(saw_gain_alt);
  EXPECT_EQ(h.agc, 0);       // back
  EXPECT_FALSE(h.gain);
  // 5 packets a second with agc on, 2 without: more than 20 % and 10 packets more
  EXPECT_NE(h.saved.find(" abA=0:"), std::string::npos);
  EXPECT_NE(h.saved.find(" abB=8:"), std::string::npos);
  EXPECT_NE(h.saved.find(" gA=0:"), std::string::npos);
  EXPECT_NE(h.saved.find(" gB=1:"), std::string::npos);
  EXPECT_TRUE(r.hasFlag("agc"));
  EXPECT_EQ(r.keyInt("nb", -1), 2);
}

TEST(Diagnose, StopRestoresInTheMiddleOfAnArm) {
  MockHost h;
  h.agc = 12;
  h.gain_ok = false;
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(true));
  // into arm B of the agc test
  while (r.state() == DIAG_RUN && h.agc != 0) {
    h.run(r, 50);
    if (h.last_tag) { uint32_t tg = h.last_tag; h.last_tag = 0; r.onTraceResult(tg, 1, 1); }
    ASSERT_LT(h.now, 1500000u);
  }
  EXPECT_EQ(h.agc, 0);        // current 12 -> alternative 0
  EXPECT_EQ(cmd(r, "diagnose stop"), "OK - stopped");
  EXPECT_EQ(h.agc, 12);
  EXPECT_EQ(cmd(r, "diagnose"), "stopped");
  int sets = h.agc_sets;
  h.run(r, 5000);
  EXPECT_EQ(h.agc_sets, sets);   // nothing touches it again
}

TEST(Diagnose, SetTempradioAndOtaAbortARun) {
  MockHost h;
  h.agc = 0;
  DiagnoseRunner r(h);
  auto intoArmB = [&]() {
    ASSERT_TRUE(r.start(true));
    while (r.state() == DIAG_RUN && h.agc == 0) {
      h.run(r, 50);
      ASSERT_LT(h.now, 3000000u);
    }
    ASSERT_EQ(h.agc, 8);
  };
  intoArmB();
  EXPECT_EQ(cmd(r, "set agc.reset.interval 4"), "(not ours)");   // not handled, but the run was stopped first
  EXPECT_EQ(h.agc, 0);
  EXPECT_EQ(r.state(), DIAG_STOPPED);
  intoArmB();
  cmd(r, "tempradio 869.5,250,11,5,10");
  EXPECT_EQ(h.agc, 0);
  EXPECT_EQ(r.state(), DIAG_STOPPED);
  intoArmB();
  h.busy = true;                       // an OTA started
  h.run(r, 100);
  EXPECT_EQ(h.agc, 0);
  EXPECT_EQ(r.state(), DIAG_STOPPED);
  EXPECT_EQ(cmd(r, "diagnose start quick"), "Err - not now");
  h.busy = false;
  // other commands do not stop it; a save by someone else does (the value would be written)
  intoArmB();
  EXPECT_EQ(cmd(r, "get agc.reset.interval"), "(not ours)");
  EXPECT_EQ(r.state(), DIAG_RUN);
  r.onPrefsSave();
  EXPECT_EQ(h.agc, 0);
  EXPECT_EQ(r.state(), DIAG_STOPPED);
}

TEST(Diagnose, SaveNeedsNoExperimentInAQuickRun) {
  MockHost h;
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(false));
  h.run(r, 100);
  r.onPrefsSave();
  EXPECT_EQ(r.state(), DIAG_RUN);   // nothing was changed: nothing to protect
  EXPECT_EQ(cmd(r, "set name x"), "(not ours)");
  EXPECT_EQ(r.state(), DIAG_STOPPED);   // ... but `set` stops any run (the spec's guard)
}

TEST(Diagnose, TraceTagMatchingTimeoutAndSkip) {
  MockHost h;
  h.nbs = 2;
  h.nb[0] = { 0x31, -4, 10 };
  h.nb[1] = { 0x32, -8, 10 };
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(true));
  while (r.state() == DIAG_RUN && h.traces == 0) h.run(r, 50);
  uint32_t tag = h.last_tag;
  EXPECT_FALSE(r.onTraceResult(tag + 1, 1, 2));   // somebody else's
  EXPECT_TRUE(r.onTraceResult(tag, -12, -4));
  EXPECT_FALSE(r.onTraceResult(tag, 1, 1));       // answered once
  h.run(r, 11000);                                // the second one is not answered: 10 s
  while (r.state() == DIAG_RUN && h.agc == 0 && h.now < 3000000) h.run(r, 50);
  h.runUntilDone(r);
  EXPECT_NE(h.saved.find(" tr=31:-12:-4,32:-:-"), std::string::npos) << h.saved;

  MockHost h2;
  h2.nbs = 1;
  h2.nb[0] = { 0x41, 0, 5 };
  h2.low_air = true;
  DiagnoseRunner r2(h2);
  ASSERT_TRUE(r2.start(true));
  h2.runUntilDone(r2);
  EXPECT_NE(h2.saved.find(" tr=skip"), std::string::npos);
  EXPECT_EQ(h2.traces, 0);
}

TEST(Diagnose, VerdictFlags) {
  MockHost h;
  h.rssi = -90;                 // noise
  h.mv = 3700;
  h.tx_mv_drop = 400;           // power
  h.repairs = 2;                // tx
  h.clock_ok = false;           // clock
  h.extra = "i2c:off1,qspi:bad,ps:low";
  h.nbs = 3;
  h.nb[0] = { 1, -30, 1 };      // median -40 (-10 dB)
  h.nb[1] = { 2, -40, 1 };
  h.nb[2] = { 3, -50, 1 };
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(true));
  bool sent = false;
  for (uint32_t t = 0; t < 1500000 && r.state() == DIAG_RUN; t += 50) {
    h.run(r, 50);
    h.tx_now = h.adverts > 0 && !sent && h.now < 1500;
    if (h.adverts > 0 && !sent && h.now >= 1500) { sent = true; h.tx++; }
    if (h.last_tag) { uint32_t tg = h.last_tag; h.last_tag = 0; r.onTraceResult(tg, -70, -25); }   // heard there at -17.5 dB, back at -6 dB
  }
  ASSERT_EQ(r.state(), DIAG_DONE);
  char w[80];
  ASSERT_TRUE(r.getKey("w", w, sizeof(w)));
  // there 11 dB worse than back is an asymmetry (txlink); both under -5 dB with a median under -5 dB: antenna
  EXPECT_STREQ(w, "noise,power,tx,txlink,antenna,agc,clock,i2c,qspi,batt") << w;
}

TEST(Diagnose, MillisWrapDuringTheRun) {
  MockHost h;
  h.now = 0xFFFFFFFFu - 20000;     // wraps in the middle of the noise window
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(false));
  h.runUntilDone(r, 400000);
  ASSERT_EQ(r.state(), DIAG_DONE);
  EXPECT_NE(h.saved.find(" win=60"), std::string::npos) << h.saved;
  EXPECT_NE(h.saved.find(" nfa=-110"), std::string::npos);
}

TEST(Diagnose, NoSamplesWhileBusyAndNoBatteryReading) {
  MockHost h;
  h.idle = false;               // never idle
  h.mv = 0;                     // no battery reading
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(false));
  h.runUntilDone(r, 400000);
  ASSERT_EQ(r.state(), DIAG_DONE);
  EXPECT_EQ(h.adverts, 0);                               // no sag to measure: no advert
  EXPECT_EQ(h.saved.find("nfa="), std::string::npos);
  EXPECT_EQ(h.saved.find("bm="), std::string::npos);
  EXPECT_NE(h.saved.find(" rx="), std::string::npos);    // the counters are still there
}

TEST(Diagnose, StoredResultIsReadAfterARestart) {
  MockHost h;
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(false));
  h.runUntilDone(r, 400000);
  h.now += 3 * 3600 * 1000;       // 3 h later
  DiagnoseRunner r2(h);            // as after a reboot: only the file is left
  EXPECT_EQ(cmd(r2, "diagnose"), "done quick 1w 3h");
  EXPECT_EQ(r2.state(), DIAG_DONE);
  EXPECT_EQ(cmd(r2, "diagnose result").substr(0, 8), std::string("d1/") + std::to_string(r2.pageCount()) + "|v=1");

  h.saved = h.saved.substr(0, h.saved.find(" w="));   // a file cut short by a reset
  DiagnoseRunner r3(h);
  EXPECT_EQ(cmd(r3, "diagnose"), "idle");
  EXPECT_EQ(cmd(r3, "diagnose result"), "Err - no result");
}

TEST(Diagnose, UsageAndOtherCommands) {
  MockHost h;
  DiagnoseRunner r(h);
  EXPECT_EQ(cmd(r, "get radio"), "(not ours)");
  EXPECT_EQ(cmd(r, "diagnosex"), "(not ours)");
  EXPECT_EQ(cmd(r, "diagnose start quick confirm"), "Err - usage: diagnose start quick|full|trace");
  EXPECT_EQ(cmd(r, "diagnose start"), "Err - usage: diagnose start quick|full|trace");
  EXPECT_EQ(cmd(r, "diagnose bogus").substr(0, 11), "Err - usage");
  EXPECT_EQ(cmd(r, "diagnose stop"), "OK - stopped");
  EXPECT_EQ(cmd(r, "diagnose"), "idle");
  EXPECT_EQ(cmd(r, "diagnose start full").substr(0, 7), "Warn - ");   // asks first, starts nothing
  EXPECT_EQ(cmd(r, "diagnose"), "idle");
  EXPECT_EQ(cmd(r, "diagnose start full confirm"), "OK - full ~15 min");
  EXPECT_EQ(cmd(r, "diagnose start full confirm").substr(0, 23), "Err - running (progress");
  EXPECT_EQ(cmd(r, "diagnose result").substr(0, 23), "Err - running (progress");
  EXPECT_EQ(cmd(r, "diagnose").substr(0, 9), "run full ");
}

TEST(Diagnose, TraceModeIsQuickPlusTraceWithoutAB) {
  MockHost h;
  h.nbs = 2;
  h.nb[0] = { 0x31, -4, 10 };
  h.nb[1] = { 0x32, -8, 10 };
  DiagnoseRunner r(h);
  EXPECT_EQ(cmd(r, "diagnose start trace"), "OK - trace ~2 min");
  EXPECT_EQ(cmd(r, "diagnose start trace"), "Err - running (progress 0%)");
  EXPECT_EQ(r.stepCount(), 7);
  while (r.state() == DIAG_RUN && h.traces == 0) h.run(r, 50);
  EXPECT_EQ(cmd(r, "diagnose").substr(0, 15), "run trace 7/7 t");
  EXPECT_TRUE(r.onTraceResult(h.last_tag, -12, -4));
  h.runUntilDone(r);                              // the second one is not answered
  ASSERT_EQ(r.state(), DIAG_DONE);
  EXPECT_NE(h.saved.find(" m=t "), std::string::npos) << h.saved;
  EXPECT_NE(h.saved.find(" tr=31:-12:-4,32:-:-"), std::string::npos) << h.saved;
  EXPECT_EQ(h.saved.find("abA="), std::string::npos);
  EXPECT_EQ(h.agc_sets, 0);
  EXPECT_EQ(h.gain_sets, 0);
  EXPECT_EQ(cmd(r, "diagnose").substr(0, 13), "done trace 0w");
  EXPECT_LT(h.now, 1000u + 200000u);              // about 2 min, no 3 min arms
}

// a full run on a host with nothing to trace: until the first arm B has begun (agc != the original)
static void runIntoArmB(MockHost& h, DiagnoseRunner& r, uint16_t orig) {
  ASSERT_TRUE(r.start(true));
  while (r.state() == DIAG_RUN && h.agc == orig) {
    h.run(r, 50);
    ASSERT_LT(h.now, 1500000u);
  }
}

TEST(Diagnose, AgcAlreadyOnIsNotFlagged) {
  MockHost h;
  h.agc = 12;                   // on: arm A (on) hears 5/s, arm B (off) 2/s
  h.gain_ok = false;
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(true));
  h.runUntilDone(r);
  ASSERT_EQ(r.state(), DIAG_DONE);
  EXPECT_FALSE(r.hasFlag("agc")) << h.saved;
  EXPECT_EQ(h.agc, 12);
}

TEST(Diagnose, UserChangeOfTheTestedSettingSurvivesAPrefsSave) {
  MockHost h;
  h.agc = 12;
  h.gain_ok = false;
  DiagnoseRunner r(h);
  runIntoArmB(h, r, 12);
  ASSERT_EQ(h.agc, 0);
  h.agc = 20;                   // the user writes a new value (app), then the prefs are saved
  r.onPrefsSave();
  EXPECT_EQ(r.state(), DIAG_STOPPED);
  EXPECT_EQ(h.agc, 20);         // not put back to 12
}

TEST(Diagnose, PrefsSaveWithoutUserChangeRestoresTheOriginal) {
  MockHost h;
  h.agc = 12;
  h.gain_ok = false;
  DiagnoseRunner r(h);
  runIntoArmB(h, r, 12);
  r.onPrefsSave();
  EXPECT_EQ(h.agc, 12);
}

TEST(Diagnose, ClearStatsStopsTheRunAndCounterResetIsSafe) {
  MockHost h;
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(false));
  h.run(r, 30000);             // into the noise window
  EXPECT_EQ(cmd(r, "clear stats"), "(not ours)");
  EXPECT_EQ(r.state(), DIAG_STOPPED);
  // a reset that the run does not see: the deltas are 0, not 4 billion
  h.rx = 1000;
  ASSERT_TRUE(r.start(false));
  h.run(r, 5000);
  h.rx = 3;
  h.ce = 0;
  h.runUntilDone(r);
  ASSERT_EQ(r.state(), DIAG_DONE);
  EXPECT_LT(r.keyInt("rx", -1), 1000000) << h.saved;
}

TEST(Diagnose, DeafAgcOffStillFlagsAgcWhenOnHearsMore) {
  MockHost h;
  h.agc = 0;
  h.gain_ok = false;
  h.rx_per_s_agc_off = 0;
  h.rx_per_s_agc_on = 1;        // 180 s: 180 vs 0
  DiagnoseRunner r(h);
  ASSERT_TRUE(r.start(true));
  h.runUntilDone(r);
  EXPECT_TRUE(r.hasFlag("agc")) << h.saved;
}

// "Err - running (progress N%)" and the % at the end of the status line: it only grows, stays below
// 100 while running, and a quick run is about half way after the power step and half the noise window
static int pctOf(const std::string& s) {
  size_t p = s.rfind('%');
  if (p == std::string::npos) return -1;
  size_t b = s.find_last_of(" (", p);
  return atoi(s.substr(b + 1, p - b - 1).c_str());
}

TEST(Diagnose, ProgressGrowsAndIsShownWhileRunning) {
  MockHost h;
  DiagnoseRunner r(h);
  EXPECT_EQ(r.progressPercent(), 0);
  cmd(r, "diagnose start quick");
  int last = 0;
  bool saw_mid = false;
  while (r.state() == DIAG_RUN) {
    h.run(r, 1000);
    if (r.state() != DIAG_RUN) break;
    std::string res = cmd(r, "diagnose result"), st = cmd(r, "diagnose");
    int p = pctOf(res);
    EXPECT_EQ(res.substr(0, 24), "Err - running (progress ") << res;
    EXPECT_EQ(pctOf(st), p) << st;
    EXPECT_GE(p, last);
    EXPECT_LE(p, 99);
    if (p >= 40 && p <= 70) saw_mid = true;
    last = p;
  }
  EXPECT_TRUE(saw_mid);
  EXPECT_EQ(r.state(), DIAG_DONE);
  EXPECT_EQ(r.progressPercent(), 100);
}

TEST(Diagnose, FullRunProgressCoversTheArms) {
  MockHost h;
  DiagnoseRunner r(h);
  cmd(r, "diagnose start full confirm");
  int last = 0;
  while (r.state() == DIAG_RUN) {
    h.run(r, 5000);
    if (r.state() != DIAG_RUN) break;
    int p = r.progressPercent();
    EXPECT_GE(p, last);
    EXPECT_LE(p, 99);
    last = p;
  }
  EXPECT_GE(last, 95);   // the last arm ends close to the end
}

TEST(Diagnose, ProgressIs100ForAStoredResultAfterRestart) {
  MockHost h;
  h.have_saved = true;
  h.saved = "v=1 m=q t=0 w=-";
  DiagnoseRunner r(h);   // fresh, as after a restart: the stored result is not read yet
  EXPECT_EQ(r.progressPercent(), 100);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
