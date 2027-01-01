// Part of UITask.cpp, included there in one translation unit: trace, range test, nearby, airtime.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- network tools: trace, nearby, airtime, range test

// a short name for a 1-byte repeater hash: the one repeater contact whose key starts with it, else hex
static void hopName(uint8_t hash, char* buf, size_t n) {
  ContactInfo c;
  char name[32];
  int hits = 0;
  int total = the_mesh.getNumContacts() + MAX_ANON_CONTACTS;   // indices include the anonymous slots
  for (int i = MAX_ANON_CONTACTS; i < total && hits < 2; i++) {
    if (the_mesh.getContactByIdx(i, c) && c.type == ADV_TYPE_REPEATER && c.id.pub_key[0] == hash) {
      if (++hits == 1) StrHelper::strncpy(name, c.name, sizeof(name));
    }
  }
  if (hits == 1) snprintf(buf, n, "%s", name);
  else snprintf(buf, n, "%02X", hash);
}

struct TraceTarget {
  char name[32];
  uint8_t hashes[MAX_PATH_SIZE];   // 1-byte repeater hashes, there and back
  uint8_t n;
};

// The round trip to a contact through the repeaters on its path. A TRACE is only passed on by
// repeaters, so it goes to the repeater itself (or the last repeater before a chat contact) and
// back the same way. false = nothing to trace: a chat contact heard directly, or no path known.
static bool traceTargetFor(const ContactInfo& c, TraceTarget& t) {
  memset(&t, 0, sizeof(t));
  if (the_mesh.isContactBlocked(c)) return false;   // blocked: stored but hidden, not offered for Trace/Range
  StrHelper::strncpy(t.name, c.name, sizeof(t.name));
  bool known = c.out_path_len != OUT_PATH_UNKNOWN;
  int k = known ? (c.out_path_len & 63) : 0;
  int sz = known ? (c.out_path_len >> 6) + 1 : 1;
  int n = 0;
  if (c.type == ADV_TYPE_REPEATER) {   // no known path: try it as a neighbour
    if (2 * k + 1 > MAX_PATH_SIZE) return false;
    for (int i = 0; i < k; i++) t.hashes[n++] = c.out_path[i * sz];
    t.hashes[n++] = c.id.pub_key[0];
    for (int i = k - 1; i >= 0; i--) t.hashes[n++] = c.out_path[i * sz];
  } else {
    if (k == 0 || 2 * k - 1 > MAX_PATH_SIZE) return false;
    for (int i = 0; i < k; i++) t.hashes[n++] = c.out_path[i * sz];
    for (int i = k - 2; i >= 0; i--) t.hashes[n++] = c.out_path[i * sz];
  }
  t.n = n;
  return true;
}

static void traceTargetForNode(const uint8_t* prefix, const char* name, TraceTarget& t) {   // a neighbour
  memset(&t, 0, sizeof(t));
  StrHelper::strncpy(t.name, name, sizeof(t.name));
  t.hashes[0] = prefix[0];
  t.n = 1;
}

#define TRACE_MIN_WAIT_MILLIS 4000

// one trace at a time, shown by TraceScreen
static struct {
  TraceTarget target;
  uint32_t tag;
  unsigned long sent_at, deadline, rtt;
  bool waiting, done, ok;
  int8_t snrs[MAX_PATH_SIZE];   // x 4, as each hop heard the one before
  int8_t final_snr;             // x 4, as this device heard the last hop
  uint8_t n;
} trace_run;

static bool startTrace(const TraceTarget& t) {
  trace_run.target = t;
  trace_run.waiting = trace_run.done = trace_run.ok = false;
  uint32_t timeout = 0;
  if (!the_mesh.sendTrace(t.hashes, t.n, trace_run.tag, timeout)) return false;
  trace_run.sent_at = millis();
  trace_run.deadline = millis() + (timeout < TRACE_MIN_WAIT_MILLIS ? TRACE_MIN_WAIT_MILLIS : timeout) + 2000;
  trace_run.waiting = true;
  return true;
}

// range test: a trace every few seconds, a buzz for each answer; it runs on with the screen off
#define RANGE_RESULTS 8
static const uint16_t RANGE_INTERVALS[] = { 15, 30, 60, 120 };
static const uint16_t HAPTIC_RANGE_MISS[] = { 60, 120, 60 };

struct RangeResult { uint32_t ts; bool ok; int8_t out4, back4; };

static struct {
  TraceTarget target;
  bool has_target, running, waiting;
  uint8_t interval_idx;
  unsigned long next_at, deadline;
  uint32_t tag;
  RangeResult res[RANGE_RESULTS];   // newest at head
  uint8_t head, count;
  uint16_t sent, ok;
  bool buzz;   // RAM only: each answer buzzes as many times as the weaker direction has link bars
} range_test;

// n pulses, 60 ms on and 120 ms off; also with vibration off in Settings (it was switched on in the Range list)
static void rangeBuzz(UITask* task, int n) {
  static const uint16_t PULSES[] = { 60, 120, 60, 120, 60, 120, 60, 120, 60 };   // 5 at most (linkBars)
  task->hapticPattern(PULSES, 2 * n - 1, true);
}

static void rangeRecord(UITask* task, bool ok, int8_t out4, int8_t back4) {
  range_test.waiting = false;
  range_test.head = (range_test.head + 1) % RANGE_RESULTS;
  if (range_test.count < RANGE_RESULTS) range_test.count++;
  RangeResult& r = range_test.res[range_test.head];
  r.ts = rtc_clock.getCurrentTime();
  r.ok = ok;
  r.out4 = out4;
  r.back4 = back4;
  if (ok) range_test.ok++;
  if (range_test.buzz) {   // a miss is silent here: two pulses would read as a weak answer
    if (ok && !task->hapticBusy()) rangeBuzz(task, ui::rangePulses(out4, back4));
  } else if (!task->hapticBusy()) {   // a message alert that is playing wins
    if (ok) task->haptic(UI_HAPTIC_ACK_MS);
    else task->hapticPattern(HAPTIC_RANGE_MISS, sizeof(HAPTIC_RANGE_MISS) / sizeof(HAPTIC_RANGE_MISS[0]));
  }
  task->refresh();
}

static bool rangeRunning() { return range_test.running; }

static void rangeStart() {
  range_test.running = true;
  range_test.waiting = false;
  range_test.head = range_test.count = 0;
  range_test.sent = range_test.ok = 0;
  range_test.next_at = millis();
}

static void rangePoll(UITask* task) {
  if (!range_test.running) return;
  if (!the_mesh.isTxAllowed()) {   // TX switched off (Settings, antenna): nothing would go out
    range_test.running = range_test.waiting = false;
    task->showAlert(T(S_TX_IS_OFF), 1500);
    task->refresh();
    return;
  }
  if (range_test.waiting && timeReached(range_test.deadline)) rangeRecord(task, false, 0, 0);
  if (!range_test.waiting && timeReached(range_test.next_at)) {
    unsigned long every = RANGE_INTERVALS[range_test.interval_idx % 4] * 1000UL;
    range_test.next_at = millis() + every;
    range_test.sent++;
    uint32_t timeout = 0;
    if (the_mesh.sendTrace(range_test.target.hashes, range_test.target.n, range_test.tag, timeout)) {
      unsigned long wait = (timeout < TRACE_MIN_WAIT_MILLIS ? TRACE_MIN_WAIT_MILLIS : timeout) + 2000;
      if (wait > every - 500) wait = every - 500;
      range_test.deadline = millis() + wait;
      range_test.waiting = true;
    } else {
      rangeRecord(task, false, 0, 0);   // nothing went out (TX off)
    }
  }
}

// nearby repeaters: a zero-hop discover request, the answers of the next seconds
#define NEARBY_MAX 16
#define NEARBY_LISTEN_MILLIS 10000

struct NearbyNode { uint8_t prefix[8]; int8_t snr_in4, snr_out4; char name[32]; };

static struct {
  NearbyNode nodes[NEARBY_MAX];   // in arrival order while listening (rows stay put), then strongest first
  int n;
  bool sorted;
  uint32_t tag;
  unsigned long until;
  bool sent;
} nearby;

static void nearbySearch() {
  nearby.n = 0;
  nearby.sorted = false;
  nearby.sent = the_mesh.sendNodeDiscover(nearby.tag);
  nearby.until = millis() + NEARBY_LISTEN_MILLIS;
}

static bool nearbyListening() { return nearby.sent && !timeReached(nearby.until); }

static void nearbySortWhenDone() {   // strongest first, once no more answers come
  if (nearby.sorted || nearbyListening()) return;
  for (int i = 1; i < nearby.n; i++) {
    NearbyNode t = nearby.nodes[i];
    int j = i;
    while (j > 0 && nearby.nodes[j - 1].snr_in4 < t.snr_in4) { nearby.nodes[j] = nearby.nodes[j - 1]; j--; }
    nearby.nodes[j] = t;
  }
  nearby.sorted = true;
}

void UITask::onTraceRecv(mesh::Packet *pkt, uint32_t tag, uint32_t auth_code, uint8_t flags,
                         const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) {
  int hops = path_len >> (flags & 3);
  _next_refresh = 0;   // a one-hop answer is also a signal reading (MyMesh)
  if (trace_run.waiting && tag == trace_run.tag) {
    trace_run.waiting = false;
    trace_run.done = trace_run.ok = true;
    trace_run.rtt = millis() - trace_run.sent_at;
    trace_run.n = hops < MAX_PATH_SIZE ? hops : MAX_PATH_SIZE;
    memcpy(trace_run.snrs, path_snrs, trace_run.n);
    trace_run.final_snr = pkt->_snr;
    haptic(UI_HAPTIC_ACK_MS);
    _next_refresh = 0;
  }
  if (range_test.running && range_test.waiting && tag == range_test.tag) {
    rangeRecord(this, true, hops > 0 ? (int8_t)path_snrs[0] : 0, pkt->_snr);
  }
}

void UITask::onControlDataRecv(const mesh::Packet* pkt) {
  if (pkt->payload_len < 14 || (pkt->payload[0] & 0xF0) != CTL_TYPE_NODE_DISCOVER_RESP) return;
  uint32_t tag;
  memcpy(&tag, &pkt->payload[2], 4);
  if (!nearbyListening() || tag != nearby.tag) return;
  const uint8_t* prefix = &pkt->payload[6];
  if (the_mesh.isPrefixBlocked(prefix, 8)) return;   // a blocked node is not listed
  for (int i = 0; i < nearby.n; i++) if (memcmp(nearby.nodes[i].prefix, prefix, 8) == 0) return;   // twice
  NearbyNode node;
  memcpy(node.prefix, prefix, 8);
  node.snr_in4 = pkt->_snr;
  node.snr_out4 = (int8_t)pkt->payload[1];
  ContactInfo* c = the_mesh.lookupContactByPubKey(prefix, 8);
  if (c) StrHelper::strncpy(node.name, c->name, sizeof(node.name));
  else snprintf(node.name, sizeof(node.name), "%02X%02X", prefix[0], prefix[1]);   // short: the SNR must fit
  int at = nearby.n;
  if (at == NEARBY_MAX) {   // full: the weakest goes, unless this one is weaker still
    at = 0;
    for (int i = 1; i < NEARBY_MAX; i++) if (nearby.nodes[i].snr_in4 < nearby.nodes[at].snr_in4) at = i;
    if (nearby.nodes[at].snr_in4 >= node.snr_in4) return;
  } else {
    nearby.n++;
  }
  nearby.nodes[at] = node;
  _next_refresh = 0;
}

// ---- trace result: each hop and how well it heard the one before, then this device

class TraceScreen : public ListScreen {
  char _lines[MAX_PATH_SIZE + 2][40];
  char _right[MAX_PATH_SIZE + 2][8];   // SNR of a hop, on the right so a long name cannot hide it
  int _n = 0;
  void build() {
    _n = 0;
    memset(_right, 0, sizeof(_right));
    if (trace_run.waiting) {
      snprintf(_lines[_n++], 40, T(S_TRACE_WAIT_FMT), (millis() - trace_run.sent_at) / 1000);
      snprintf(_lines[_n++], 40, T(S_HOPS_FMT), trace_run.target.n);
      return;
    }
    if (!trace_run.ok) {
      snprintf(_lines[_n++], 40, "%s", trace_run.done ? T(S_TRACE_NONE) : failText(S_SEND_FAIL));
      return;
    }
    char name[32];
    for (int i = 0; i < trace_run.n && i < trace_run.target.n && _n < MAX_PATH_SIZE; i++) {
      hopName(trace_run.target.hashes[i], name, sizeof(name));
      snprintf(_right[_n], 8, "%+.1f", trace_run.snrs[i] / 4.0f);
      snprintf(_lines[_n++], 40, "%s", name);
    }
    snprintf(_right[_n], 8, "%+.1f", trace_run.final_snr / 4.0f);
    snprintf(_lines[_n++], 40, "%s", T(S_ME));
    unsigned long tenths = (trace_run.rtt + 50) / 100;
    snprintf(_lines[_n++], 40, T(S_MS_FMT), tenths / 10, tenths % 10);
  }
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", trace_run.target.name); }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _lines[i]); }
  void rightText(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _right[i]); }
  bool rightFirst() override { return true; }
  bool onEnter(int i) override {   // again
    if (trace_run.waiting) return true;
    if (!startTrace(trace_run.target)) _task->showAlert(failText(S_SEND_FAIL), 1500);
    reset();
    return true;
  }
public:
  TraceScreen(UITask* task) : ListScreen(task) { }
  int render(DisplayDriver& d) override {
    build();
    int next = ListScreen::render(d);
    return trace_run.waiting && next > 1000 ? 1000 : next;
  }
};

static TraceScreen* trace_screen;

// the deadline also passes with the trace screen closed: a late answer then buzzes no more
static void tracePoll(UITask* task) {
  if (trace_run.waiting && timeReached(trace_run.deadline)) {
    trace_run.waiting = false;
    trace_run.done = true;
    task->refresh();
  }
}

static void openTrace(UITask* task, const TraceTarget& t) {
  if (!startTrace(t)) {
    task->showAlert(failText(S_SEND_FAIL), 1500);
    return;
  }
  trace_screen->reset();
  task->push(trace_screen);
}

static void traceContact(UITask* task, const ContactInfo& c) {
  TraceTarget t;
  if (!traceTargetFor(c, t)) { task->showAlert(T(S_TRACE_NO_PATH), 1500); return; }
  openTrace(task, t);
}

// ---- range test

class RangeScreen;
static RangeScreen* range_screen;
static UIScreen* range_graph;
static void openTargetPick(UITask* task);

class RangeScreen : public ListScreen {
  enum { R_TARGET, R_RUN, R_EVERY, R_STATS, R_GRAPH, R_BUZZ, R_FIRST_RESULT };
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_RANGE)); }
  int count() override { return R_FIRST_RESULT + range_test.count; }
  void label(int i, char* buf, size_t n) override {
    switch (i) {
      case R_TARGET:
        snprintf(buf, n, "%s", range_test.has_target ? range_test.target.name : T(S_PICK_TARGET));
        break;
      case R_RUN: snprintf(buf, n, "%s", T(range_test.running ? S_STOP : S_START)); break;
      case R_EVERY: snprintf(buf, n, T(S_EVERY_FMT), RANGE_INTERVALS[range_test.interval_idx % 4]); break;
      case R_STATS: snprintf(buf, n, T(S_OK_OF_FMT), range_test.ok, range_test.sent); break;
      case R_GRAPH: snprintf(buf, n, "%s", T(S_GRAPH)); break;
      case R_BUZZ: snprintf(buf, n, "%s", T(range_test.buzz ? S_BUZZ_YES : S_BUZZ_NO)); break;
      default: {
        const RangeResult& r = range_test.res[(range_test.head - (i - R_FIRST_RESULT) + RANGE_RESULTS) % RANGE_RESULTS];
        char when[8] = "";
        if (r.ts >= VALID_EPOCH) {
          uint32_t local = ui::localTime(r.ts, _task->prefs()->tz_offset, _task->prefs()->ui_dst);
          snprintf(when, sizeof(when), "%02lu:%02lu", (unsigned long)((local / 3600) % 24), (unsigned long)((local / 60) % 60));
        }
        if (r.ok) snprintf(buf, n, "%s %+d/%+d", when, (r.out4 + (r.out4 >= 0 ? 2 : -2)) / 4, (r.back4 + (r.back4 >= 0 ? 2 : -2)) / 4);
        else snprintf(buf, n, "%s --", when);
      }
    }
  }
  bool onEnter(int i) override {
    switch (i) {
      case R_TARGET: openTargetPick(_task); break;
      case R_RUN:
        if (range_test.running) { range_test.running = false; range_test.waiting = false; }
        else if (!range_test.has_target) openTargetPick(_task);
        else if (!the_mesh.isTxAllowed()) _task->showAlert(T(S_TX_IS_OFF), 1500);
        else rangeStart();
        _task->haptic(UI_HAPTIC_ACK_MS);
        break;
      case R_EVERY: range_test.interval_idx = (range_test.interval_idx + 1) % 4; break;
      case R_GRAPH: _task->push(range_graph); break;
      case R_BUZZ: range_test.buzz = !range_test.buzz; break;
      default: break;
    }
    return true;
  }
public:
  RangeScreen(UITask* task) : ListScreen(task) { }
  int render(DisplayDriver& d) override {
    int next = ListScreen::render(d);
    return range_test.running && next > 1000 ? 1000 : next;
  }
};

// one direction: s = 0 up (out, solid), 1 down (back, dotted). noipa: GCC unrolled the two passes inside render() or
// cloned this for s = 0 and 1, and doubled it.
#if defined(__clang__)
#define RANGE_NO_IPA __attribute__((noinline))   // clang has no noipa (the host simulator on macOS)
#else
#define RANGE_NO_IPA __attribute__((noipa))
#endif
static RANGE_NO_IPA void rangeGraphSide(DisplayDriver& d, int s, int gt, int gh) {
  const int STEP = 18;   // 8 results span the width
  const RangeResult* last = range_test.count ? &range_test.res[range_test.head] : NULL;
  char buf[8] = "--";
  if (last && last->ok) fmtSnr(buf, sizeof(buf), s ? last->back4 : last->out4);
  drawArrow(d, s * 64 + 1, ROW_TOP + 5, s == 0);
  drawBigNumber(d, s * 64 + 7, ROW_TOP, buf, BIG_LEFT);
  int px = -1, py = 0;
  for (int k = 0; k < range_test.count; k++) {
    const RangeResult& r = range_test.res[(range_test.head - (range_test.count - 1) + k + RANGE_RESULTS) % RANGE_RESULTS];
    int x = 1 + k * STEP;
    if (!r.ok) {
      if (s == 0) d.fillRect(x, d.height() - 3, 1, 3);
      px = -1;
      continue;
    }
    int y = ui::graphY(s ? r.back4 : r.out4, gt, gh);
    for (int xx = px; px >= 0 && xx <= x; xx++) {
      if (s == 0 || xx % 2 == 0) d.fillRect(xx, py + (y - py) * (xx - px) / STEP, 1, 1);
    }
    d.fillRect(x - 1 + s, y - 1 + s, 3 - 2 * s, 3 - 2 * s);   // a dot on each result: 3x3 up, 1x1 down
    px = x;
    py = y;
  }
}

// the last answer in big numbers (arrows as everywhere: up = how it hears us, down = how we hear it), and below
// the last results as lines on a -20..+15 dB scale: up = solid, down = dotted, a miss = a tick at the bottom.
// A new answer redraws it (rangeRecord); the test runs on while it is open.
class RangeGraphScreen : public UIScreen {
  UITask* _task;
public:
  RangeGraphScreen(UITask* task) : _task(task) { }
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::title_txt);
    drawMarquee(d, 0, TEXT_DY, range_test.target.name, d.width() / CW, 0, false);
    drawTitleRule(d);
    d.setColor(UIColor::primary_txt);
    const int GT = ROW_TOP + BIGDIG_H + 2, GH = d.height() - GT;
    for (int x = 0; x < d.width(); x += 4) d.fillRect(x, ui::graphY(0, GT, GH), 1, 1);   // 0 dB
    rangeGraphSide(d, 0, GT, GH);
    rangeGraphSide(d, 1, GT, GH);
    return 1000;
  }
};

static void setRangeTarget(UITask* task, const TraceTarget& t) {
  range_test.running = range_test.waiting = false;
  range_test.target = t;
  range_test.has_target = true;
  range_test.head = range_test.count = 0;
  range_test.sent = range_test.ok = 0;
  if (task->current() != range_screen) { range_screen->reset(); task->push(range_screen); }
}

// what a trace or range test can go to: repeaters, then chat contacts reached through repeaters,
// most recently heard first
#define PICK_MAX 24

class TargetPickScreen : public ListScreen {
  struct Item { uint8_t prefix[6]; uint32_t lastmod; bool rpt; };
  Item* _items = NULL;
  int _n = 0;
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_PICK_TARGET)); }
  int count() override { return _n; }
  const char* emptyText() override { return T(S_NO_TARGETS); }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override { return _items[i].rpt ? icon_tower : icon_person; }
  void label(int i, char* buf, size_t n) override {
    ContactInfo* c = the_mesh.lookupContactByPubKey(_items[i].prefix, 6);
    snprintf(buf, n, "%s", c ? c->name : "?");
  }
  bool onEnter(int i) override {
    ContactInfo* c = the_mesh.lookupContactByPubKey(_items[i].prefix, 6);
    TraceTarget t;
    if (!c || !traceTargetFor(*c, t)) return true;
    _task->pop();
    setRangeTarget(_task, t);
    return true;
  }
public:
  TargetPickScreen(UITask* task) : ListScreen(task) { }
  void open() {
    if (_items == NULL) _items = new Item[PICK_MAX];
    _n = 0;
    if (_items == NULL) { reset(); return; }   // no memory: an empty list rather than a crash
    ContactInfo c;
    TraceTarget t;
    int total = the_mesh.getNumContacts() + MAX_ANON_CONTACTS;
    for (int i = MAX_ANON_CONTACTS; i < total; i++) {
      if (!the_mesh.getContactByIdx(i, c) || c.type == ADV_TYPE_NONE || !traceTargetFor(c, t)) continue;
      Item it;
      memcpy(it.prefix, c.id.pub_key, sizeof(it.prefix));
      it.lastmod = c.lastmod;
      it.rpt = c.type == ADV_TYPE_REPEATER;
      // keep the PICK_MAX best: repeaters first, then the most recently heard
      int at = _n < PICK_MAX ? _n++ : PICK_MAX;
      while (at > 0 && (it.rpt > _items[at - 1].rpt || (it.rpt == _items[at - 1].rpt && it.lastmod > _items[at - 1].lastmod))) {
        if (at < PICK_MAX) _items[at] = _items[at - 1];
        at--;
      }
      if (at < PICK_MAX) _items[at] = it;
    }
    reset();
  }
};

static TargetPickScreen* target_pick;

static void openTargetPick(UITask* task) {
  target_pick->open();
  task->push(target_pick);
}

// ---- nearby repeaters

class NodeScreen;
static NodeScreen* node_screen;

class NearbyScreen : public ListScreen {
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override {
    if (nearby.n > 0) snprintf(buf, n, "%s %d", T(S_NEARBY), nearby.n);
    else snprintf(buf, n, "%s", T(S_NEARBY));
  }
  int count() override { return nearby.n; }
  const char* emptyText() override {
    if (!nearby.sent) return T(S_TX_IS_OFF);
    return nearbyListening() ? T(S_SEARCHING) : T(S_NO_ANSWER);
  }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override { return icon_tower; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", nearby.nodes[i].name); }
  void rightText(int i, char* buf, size_t n) override {
    int v = nearby.nodes[i].snr_in4;
    snprintf(buf, n, "%+d", (v + (v >= 0 ? 2 : -2)) / 4);
  }
  bool rightFirst() override { return true; }
  bool onEnter(int i) override;
  bool onContext(int i) override {   // hold: search again
    if (nearbyListening()) return true;
    nearbySearch();
    reset();
    return true;
  }
public:
  NearbyScreen(UITask* task) : ListScreen(task) { }
  void open() {
    if (!nearbyListening()) nearbySearch();
    reset();
  }
  int render(DisplayDriver& d) override {
    if (!nearby.sorted && !nearbyListening() && _sel < nearby.n) {   // keep the cursor on its repeater
      uint8_t prefix[8];
      memcpy(prefix, nearby.nodes[_sel].prefix, sizeof(prefix));
      nearbySortWhenDone();
      for (int i = 0; i < nearby.n; i++) if (memcmp(nearby.nodes[i].prefix, prefix, sizeof(prefix)) == 0) select(i);
    }
    nearbySortWhenDone();
    int next = ListScreen::render(d);
    return nearbyListening() && next > 500 ? 500 : next;
  }
};

static NearbyScreen* nearby_screen;

// one nearby repeater: both directions of the link, then trace or range test
class NodeScreen : public ListScreen {
  NearbyNode _node;
  char _lines[3][40];
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", _node.name); }
  int count() override { return 5; }
  void label(int i, char* buf, size_t n) override {
    if (i < 3) snprintf(buf, n, "%s", _lines[i]);
    else snprintf(buf, n, "%s", T(i == 3 ? S_TRACE : S_RANGE));
  }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override { return i == 0 ? icon_up : i == 1 ? icon_down : NULL; }
  bool onEnter(int i) override {
    if (i < 3) return true;
    TraceTarget t;
    traceTargetForNode(_node.prefix, _node.name, t);
    if (i == 3) openTrace(_task, t);
    else setRangeTarget(_task, t);
    return true;
  }
public:
  NodeScreen(UITask* task) : ListScreen(task) { }
  void open(const NearbyNode& node) {
    _node = node;
    // arrows: up = how it hears us, down = how we hear it
    snprintf(_lines[0], 40, "%+.1f", node.snr_out4 / 4.0f);
    snprintf(_lines[1], 40, "%+.1f", node.snr_in4 / 4.0f);
    char hex[20];
    snprintf(hex, sizeof(hex), "%02X%02X%02X", node.prefix[0], node.prefix[1], node.prefix[2]);
    snprintf(_lines[2], 40, T(S_ID_FMT), hex);
    reset();
  }
};

bool NearbyScreen::onEnter(int i) {
  node_screen->open(nearby.nodes[i]);
  _task->push(node_screen);
  return true;
}

// ---- airtime and radio counters, live

class AirtimeScreen : public ListScreen {
  char _lines[11][40];
  int _n = 0;
  __attribute__((noinline)) void build() {   // else GCC inlines it into render() and open() alike: two 900 byte copies
    _n = 0;
    uint32_t win = _task->airtimeWindowSecs();
    uint32_t tx = _task->txAirtimeLastHour();
    uint32_t permille = win > 0 ? (uint32_t)((uint64_t)tx / win) : 0;   // ms per s = 1/1000
    snprintf(_lines[_n++], 40, T(S_AIR_HOUR_FMT), (int)(permille / 10), (int)(permille % 10));
    char total[12];
    formatAge(total, sizeof(total), the_mesh.getTotalAirTime() / 1000);
    snprintf(_lines[_n++], 40, T(S_AIR_TOTAL_FMT), total);
    snprintf(_lines[_n++], 40, T(S_TXN_FMT), (unsigned long)radio_driver.getPacketsSent());
    snprintf(_lines[_n++], 40, T(S_RX_FMT), (unsigned long)radio_driver.getPacketsRecv());
    snprintf(_lines[_n++], 40, T(S_ERR_FMT), (unsigned long)radio_driver.getPacketsRecvErrors());
    snprintf(_lines[_n++], 40, T(S_NOISE_FMT), radio_driver.getNoiseFloor());
    // shown only when it happened: transmits whose PA settings had to be put back, radio errors
    if (radio_driver.getTxRepairs() > 0) snprintf(_lines[_n++], 40, T(S_TX_FIX_FMT), (unsigned long)radio_driver.getTxRepairs());
    if (radio_driver.getLastDeviceErrors()) snprintf(_lines[_n++], 40, T(S_RADIO_ERR_FMT), (unsigned)radio_driver.getLastDeviceErrors());
    if (rx_any) {
      snprintf(_lines[_n++], 40, T(S_SNR_FMT), rx_snr);
      snprintf(_lines[_n++], 40, T(S_RSSI_FMT), (int)radio_driver.getLastRSSI());
    }
  }
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_AIRTIME)); }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _lines[i]); }
public:
  AirtimeScreen(UITask* task) : ListScreen(task) { }
  int render(DisplayDriver& d) override { build(); return ListScreen::render(d); }
  void open() { build(); reset(); }
};

static AirtimeScreen* airtime_screen;

// ---- spectrum: the channel's signal over the last ~30 s, one bar per 0.5 s. A bar is the strongest idle
// reading (RSSI between packets, read every 50 ms, so a short carrier or interference shows) or, when a packet
// came in during that half second, the packet's own RSSI. The dotted line is the noise floor the radio keeps;
// on top NF / now / peak, at the bottom the channel. Nothing is read while the screen is off.
class SpectrumScreen : public UIScreen {
  UITask* _task;
  enum { N = 64, STEP_MILLIS = 500, SAMPLE_MILLIS = 50, FLOOR = -125, CEIL = -70 };
  int8_t _hist[N];      // dBm, newest at _head; 0 = no sample yet
  uint8_t _head = 0, _count = 0;
  unsigned long _next = 0, _next_sample = 0;
  uint32_t _rx_seen = 0;
  float _idle_max = 0;  // the strongest idle reading of this half second (0 = none yet)
  bool _any_idle = false;   // at least one idle reading since open (none: receive power save, packets only)
  bool _paused = false;

  static int yOf(int dbm, int top, int h) {
    if (dbm < FLOOR) dbm = FLOOR;
    if (dbm > CEIL) dbm = CEIL;
    return top + h - 1 - (dbm - FLOOR) * (h - 1) / (CEIL - FLOOR);
  }
public:
  SpectrumScreen(UITask* task) : _task(task) { }
  void open() {
    memset(_hist, 0, sizeof(_hist));
    _head = _count = 0;
    _next = millis() + STEP_MILLIS;
    _rx_seen = radio_driver.getPacketsRecv();
    _next_sample = millis();
    _idle_max = 0;
    _any_idle = false;
    _paused = false;
  }
  void poll() override {
    if (_paused || !_task->displayOn()) return;   // paused or screen off: no SPI reads, no history
    if (timeReached(_next_sample)) {   // a few reads per bar, not one per loop (each is an SPI exchange)
      _next_sample = millis() + SAMPLE_MILLIS;
      float rssi;
      if (radio_driver.sampleIdleRSSI(rssi) && rssi < 0) {   // between packets only
        if (_idle_max == 0 || rssi > _idle_max) _idle_max = rssi;
        _any_idle = true;
      }
    }
    if (!timeReached(_next)) return;
    _next = millis() + STEP_MILLIS;
    int v = 0;
    uint32_t rx = radio_driver.getPacketsRecv();
    if (rx != _rx_seen) { _rx_seen = rx; v = (int)radio_driver.getLastRSSI(); }   // a packet: its level
    else if (_idle_max != 0) v = (int)_idle_max;
    else if (_count > 0 && _hist[_head] != 0 && _any_idle) v = _hist[_head];   // no reading (busy): as before
    if (v < -127) v = -127;
    if (v > -1 && v != 0) v = -1;
    _idle_max = 0;
    _head = (_head + 1) % N;
    _hist[_head] = (int8_t)v;
    if (_count < N) _count++;
  }
  int render(DisplayDriver& d) override {
    useSize(d, SIZE_TINY);
    d.setColor(UIColor::primary_txt);
    int nf = radio_driver.getNoiseFloor();
    int now = _count > 0 ? _hist[_head] : 0;
    int pk = 0;
    for (int i = 0; i < _count; i++) {
      int v = _hist[(_head - i + N) % N];
      if (v != 0 && (pk == 0 || v > pk)) pk = v;
    }
    char buf[40], a[6], b[6], c[6];
    if (nf < 0) snprintf(a, sizeof(a), "%d", nf); else snprintf(a, sizeof(a), "--");   // not calibrated yet
    if (now != 0) snprintf(b, sizeof(b), "%d", now); else snprintf(b, sizeof(b), "--");
    if (pk != 0) snprintf(c, sizeof(c), "%d", pk); else snprintf(c, sizeof(c), "--");
    snprintf(buf, sizeof(buf), T(S_SPEC_TOP_FMT), a, b, c);
    d.drawTextCentered(d.width() / 2, 0, buf);
    if (_paused) { d.fillRect(0, 11, 2, 6); d.fillRect(4, 11, 2, 6); }
    // the graph: x = time (newest on the right), 2 px per bar
    const int TOP = 10, H = 44, W = N * 2;
    int x0 = (d.width() - W) / 2;
    if (_count > 0 && !_any_idle && pk == 0) drawLines(d, TOP, 3, T(S_SPEC_NO_IDLE), 2);   // power save: packets only, none yet
    for (int i = 0; i < _count; i++) {
      int v = _hist[(_head - i + N) % N];
      if (v == 0) continue;
      int x = x0 + W - 2 - i * 2;
      int y = yOf(v, TOP, H);
      d.fillRect(x, y, 1, TOP + H - y);
    }
    if (nf < 0) {   // the noise floor, dotted
      int y = yOf(nf, TOP, H);
      for (int x = x0; x < x0 + W; x += 3) d.fillRect(x, y, 1, 1);
    }
    for (int x = x0; x < x0 + W; x += 2) d.fillRect(x, TOP + H, 1, 1);   // the base line
    NodePrefs* p = _task->prefs();
    char bw[10];
    ui::formatBw(bw, sizeof(bw), p->bw);
    snprintf(buf, sizeof(buf), "%.3f SF%d BW%s", p->freq, p->sf, bw);
    d.drawTextCentered(d.width() / 2, 56, buf);
    return STEP_MILLIS;
  }
  bool handleInput(char c) override {
    if (c == KEY_ENTER) { _paused = !_paused; return true; }
    if (c == KEY_CONTEXT_MENU) { open(); return true; }
    return false;
  }
};

static SpectrumScreen* spectrum_screen;

// ---- band scan: sweeps 32 frequencies (0.1 MHz step, 3.2 MHz span centered on the current channel),
// one bin per 40 ms, restoring the radio immediately after each sample. Each sample retunes the radio twice,
// so reception has gaps while it runs: "RX пауза" says so and it stops by itself after 2 minutes (Petko
// 2026-12-19). Never while a temporary radio (tempradio / LoRa OTA) is on: the sample would return to the
// normal channel. Turn moves the cursor; short press pauses / resumes, long press clears peak hold.
class BandScanScreen : public UIScreen {
  UITask* _task;
  enum { N = 32, STEP_MILLIS = 40, FLOOR = -125, CEIL = -60 };
  static const unsigned long RUN_MILLIS = 120000UL;
  int8_t _cur[N], _peak[N];
  uint8_t _idx = 0, _cursor = N / 2;
  unsigned long _next = 0, _run_from = 0;
  bool _any_ok = false, _tried = false, _paused = false, _side = false;

  float freqOf(int i) const { return _task->prefs()->freq + (i - N / 2) * 0.1f; }
  static int yOf(int dbm, int top, int h) {
    if (dbm < FLOOR) dbm = FLOOR;
    if (dbm > CEIL) dbm = CEIL;
    return top + h - 1 - (dbm - FLOOR) * (h - 1) / (CEIL - FLOOR);
  }
  void resume() { _paused = false; _run_from = millis(); }
public:
  BandScanScreen(UITask* task) : _task(task) { }
  bool wantsAccel() override { return true; }
  void open() {
    memset(_cur, 0, sizeof(_cur));
    memset(_peak, 0, sizeof(_peak));
    _idx = 0;
    _cursor = N / 2;
    _next = millis();
    _any_ok = _tried = _side = false;
    resume();
  }
  void poll() override {
    if (_paused || !_task->displayOn()) return;
    if (millis() - _run_from >= RUN_MILLIS) {   // stops by itself: the radio misses packets while it runs
      _paused = true;
      _task->showAlert(T(S_BAND_STOPPED), 1500);
      return;
    }
    if (!timeReached(_next)) return;
    _next = millis() + STEP_MILLIS;
    _side = the_mesh.radioOnSideChannel();
    if (_side) return;
    NodePrefs* p = _task->prefs();
    float rssi = 0;
    _tried = true;
    if (radio_driver.sampleFreqRSSI(freqOf(_idx), p->freq, p->bw, p->sf, p->cr, rssi) && rssi < 0) {
      int v = (int)rssi;
      if (v < -127) v = -127;
      if (v > -1) v = -1;
      _cur[_idx] = (int8_t)v;
      if (_peak[_idx] == 0 || v > _peak[_idx]) _peak[_idx] = (int8_t)v;
      _any_ok = true;
    }
    _idx = (_idx + 1) % N;
  }
  int render(DisplayDriver& d) override {
    useSize(d, SIZE_TINY);
    d.setColor(UIColor::primary_txt);
    char buf[40], cbuf[6], pbuf[6];
    int cv = _cur[_cursor], pv = _peak[_cursor];
    if (cv != 0) snprintf(cbuf, sizeof(cbuf), "%d", cv); else snprintf(cbuf, sizeof(cbuf), "--");
    if (pv != 0) snprintf(pbuf, sizeof(pbuf), "%d", pv); else snprintf(pbuf, sizeof(pbuf), "--");
    snprintf(buf, sizeof(buf), "%.1f %s PK%s", freqOf(_cursor), cbuf, pbuf);
    d.drawTextCentered(d.width() / 2, 0, buf);
    if (_paused) { d.fillRect(0, 11, 2, 6); d.fillRect(4, 11, 2, 6); }
    const int TOP = 10, H = 43, W = N * 4;
    int x0 = (d.width() - W) / 2;
    if (_side) drawLines(d, TOP, 3, T(S_BAND_SIDE), 2);
    else if (_tried && !_any_ok) drawLines(d, TOP, 3, T(S_BAND_NO_IDLE), 2);
    for (int i = 0; i < N; i++) {
      int x = x0 + i * 4;
      if (_cur[i] != 0) {
        int y = yOf(_cur[i], TOP, H);
        d.fillRect(x, y, 3, TOP + H - y);
      }
      if (_peak[i] != 0) {
        int yp = yOf(_peak[i], TOP, H);
        d.fillRect(x, yp, 3, 1);
      }
      if (i == _cursor) d.fillRect(x + 1, TOP, 1, 3);
    }
    for (int x = x0; x < x0 + W; x += 2) d.fillRect(x, TOP + H, 1, 1);
    d.fillRect(x0 + (N / 2) * 4 + 1, TOP + H + 1, 1, 2);   // current channel marker
    // bottom row: the span, and in the middle "RX пауза" while it scans (the channel itself when stopped)
    char lo[8], hi[8];
    snprintf(lo, sizeof(lo), "%.1f", freqOf(0));
    snprintf(hi, sizeof(hi), "%.1f", freqOf(N - 1));
    d.setCursor(0, 56); d.print(lo);
    d.drawTextRightAlign(d.width(), 56, hi);
    if (!_paused && !_side) snprintf(buf, sizeof(buf), "%s", T(S_RX_PAUSE));
    else snprintf(buf, sizeof(buf), "%.1f", freqOf(N / 2));
    d.drawTextCentered(d.width() / 2, 56, buf);
    return 120;
  }
  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_RIGHT) { _cursor = (_cursor + 1) % N; return true; }
    if (c == KEY_PREV || c == KEY_LEFT)  { _cursor = (_cursor + N - 1) % N; return true; }
    if (c == KEY_ENTER) { if (_paused) resume(); else _paused = true; return true; }
    if (c == KEY_CONTEXT_MENU) { memset(_peak, 0, sizeof(_peak)); resume(); return true; }
    return false;
  }
};

static BandScanScreen* band_scan_screen;

// ---- traffic log: ring buffer of the last packets seen on the air (RX and TX)
class TrafficScreen : public ListScreen {
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_TRAFFIC)); }
  int count() override { return _task->trafficCount(); }
  const char* emptyText() override { return T(S_NO_TRAFFIC); }
  void label(int i, char* buf, size_t n) override {
    const UITask::TrafficEntry* e = _task->trafficAt(i);
    if (!e) { buf[0] = 0; return; }
    // short so the age fits on the right; RSSI / SNR / size are in the details (press)
    snprintf(buf, n, "%s %s h%u", e->tx ? "TX" : "RX", ui::packetTypeName(e->type), e->hops);
  }
  void rightText(int i, char* buf, size_t n) override {
    const UITask::TrafficEntry* e = _task->trafficAt(i);
    if (!e) { buf[0] = 0; return; }
    formatAge(buf, n, (millis() - e->at_ms) / 1000UL);
  }
  bool onEnter(int i) override {
    const UITask::TrafficEntry* e = _task->trafficAt(i);
    if (!e) return false;
    char msg[64], snr[10];
    if (e->tx) {
      snprintf(msg, sizeof(msg), "TX %s h%u %uB", ui::packetTypeName(e->type), e->hops, e->len);
    } else {
      fmtSnr(snr, sizeof(snr), e->snr4);
      snprintf(msg, sizeof(msg), "RX %s h%u %ddBm SNR%s %uB", ui::packetTypeName(e->type), e->hops, (int)e->rssi, snr, e->len);
    }
    _task->showAlert(msg, 2500);
    return true;
  }
public:
  TrafficScreen(UITask* task) : ListScreen(task) { }
};

static TrafficScreen* traffic_screen;

class NetworkMenuScreen : public ListScreen {
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_NETWORK)); }
  int count() override { return 6; }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override {
    static const uint8_t* const ICONS[6] = { icon_tower, icon_radio, icon_range, icon_traffic, icon_bolt, icon_bars };
    return ICONS[i];
  }
  void label(int i, char* buf, size_t n) override {
    static const StrId L[] = { S_NEARBY, S_SPECTRUM, S_BAND_SCAN, S_TRAFFIC, S_AIRTIME, S_RANGE };
    snprintf(buf, n, "%s", T(L[i]));
  }
  bool onEnter(int i) override {
    if (i == 0) { nearby_screen->open(); _task->push(nearby_screen); }
    else if (i == 1) { spectrum_screen->open(); _task->push(spectrum_screen); }
    else if (i == 2) { band_scan_screen->open(); _task->push(band_scan_screen); }
    else if (i == 3) { traffic_screen->reset(); _task->push(traffic_screen); }
    else if (i == 4) { airtime_screen->open(); _task->push(airtime_screen); }
    else { range_screen->reset(); _task->push(range_screen); }
    return true;
  }
public:
  NetworkMenuScreen(UITask* task) : ListScreen(task) { }
};


void UITask::sampleAirtime() {
  _air_head = (_air_head + 1) % 61;
  if (_air_count < 61) _air_count++;
  _air_total[_air_head] = the_mesh.getTotalAirTime();
  _air_at[_air_head] = millis();
}

uint32_t UITask::txAirtimeLastHour() {
  if (_air_count == 0) return the_mesh.getTotalAirTime();
  int oldest = (_air_head - (_air_count - 1) + 61) % 61;
  return the_mesh.getTotalAirTime() - _air_total[oldest];
}

uint32_t UITask::airtimeWindowSecs() {
  if (_air_count == 0) return millis() / 1000;
  int oldest = (_air_head - (_air_count - 1) + 61) % 61;
  return (millis() - _air_at[oldest]) / 1000;
}

