// SPDX-License-Identifier: GPL-3.0-only
#include "MsgStore.h"
#include <string.h>
#include <stdio.h>
#include <algorithm>

namespace l2 {

// record: A7 type len_lo len_hi crc_lo crc_hi body[len]
enum : uint8_t { MAGIC = 0xA7, R_MSG = 1, R_STATE = 2, R_READ = 3, R_NAME = 4, R_MUTED = 5 };
static constexpr int HEAD = 6, MSG_HEAD = 13, MAX_BODY = MSG_HEAD + MAX_TEXT;

static uint16_t crc16(const uint8_t* p, int n, uint16_t c = 0xFFFF) {       // half a byte at once: a start reads every message there is
  static const uint16_t T[16] = {0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7, 0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF};
  while (n--) { uint8_t b = *p++; c = c << 4 ^ T[c >> 12 ^ b >> 4]; c = c << 4 ^ T[c >> 12 ^ (b & 15)]; }
  return c;
}
static uint16_t recCrc(uint8_t type, const uint8_t* body, int len) {
  uint8_t h[3] = {type, (uint8_t)len, (uint8_t)(len >> 8)};
  return crc16(body, len, crc16(h, 3));
}
static void w32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); }
static uint32_t r32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

bool ConvKey::operator==(const ConvKey& o) const { return kind == o.kind && memcmp(id, o.id, 6) == 0; }

void MsgStore::fileName(const ConvKey& k, char* o) {
  sprintf(o, "%c%02x%02x%02x%02x%02x%02x.log", k.kind, k.id[0], k.id[1], k.id[2], k.id[3], k.id[4], k.id[5]);
}

// f(type, body, len) for every good record from this place on, which may lie inside one; false = the file ends in the middle of one
template <class F> bool MsgStore::scan(const char* name, F f, long ofs) {
  std::vector<uint8_t> buf(4096);
  long total = _fs.size(name);
  int have = 0;
  bool clean = true;
  while (true) {
    int n = _fs.read(name, ofs, buf.data() + have, (int)buf.size() - have);
    if (n > 0) { ofs += n; have += n; }
    bool eof = n <= 0 || ofs >= total;
    int p = 0;
    while (p < have) {
      if (buf[p] != MAGIC) { p++; clean = false; continue; }
      if (have - p < HEAD) { if (eof) { p = have; clean = false; } break; }
      int len = buf[p + 2] | buf[p + 3] << 8;
      if (len > MAX_BODY) { p++; clean = false; continue; }
      if (have - p < HEAD + len) { if (!eof) break; p++; clean = false; continue; }
      const uint8_t* body = &buf[p + HEAD];
      if (recCrc(buf[p + 1], body, len) != (buf[p + 4] | buf[p + 5] << 8)) { p++; clean = false; continue; }
      f(buf[p + 1], body, len);
      p += HEAD + len;
      clean = true;
    }
    memmove(buf.data(), buf.data() + p, have - p);
    have -= p;
    if (eof) return clean && have == 0;
  }
}

bool MsgStore::put(const char* name, uint8_t type, const uint8_t* body, int len) {
  uint8_t b[HEAD + MAX_BODY];
  uint16_t c = recCrc(type, body, len);
  b[0] = MAGIC; b[1] = type; b[2] = len; b[3] = len >> 8; b[4] = c; b[5] = c >> 8;
  if (len) memcpy(b + HEAD, body, len);
  return _fs.append(name, b, HEAD + len);
}
static int packMsg(const Msg& m, uint8_t* b) {
  w32(b, m.id); w32(b + 4, m.ts);
  b[8] = m.out; b[9] = m.state; b[10] = m.hops; b[11] = (uint8_t)m.snr4; b[12] = m.mention;
  int n = std::min<int>(m.text.size(), MAX_TEXT);
  while (n > 0 && n < (int)m.text.size() && ((uint8_t)m.text[n] & 0xC0) == 0x80) n--;   // never half a letter
  memcpy(b + MSG_HEAD, m.text.data(), n);
  return MSG_HEAD + n;
}
static bool unpackMsg(const uint8_t* b, int len, Msg& m) {
  if (len < MSG_HEAD) return false;
  m.id = r32(b); m.ts = r32(b + 4);
  m.out = b[8]; m.state = b[9]; m.hops = b[10]; m.snr4 = (int8_t)b[11]; m.mention = b[12];
  m.text.assign((const char*)b + MSG_HEAD, len - MSG_HEAD);
  return true;
}
bool MsgStore::writeMsg(const char* name, const Msg& m) {
  uint8_t b[MAX_BODY];
  return put(name, R_MSG, b, packMsg(m, b));
}

static bool forHome(const Conv& c, const Msg& m) { return !m.out && (c.key.kind == 'd' || m.mention); }

void MsgStore::load(const char* name) {
  Conv c;
  unsigned v[6];
  if (strlen(name) != 17 || (name[0] != 'd' && name[0] != 'c') || strcmp(name + 13, ".log") ||
      sscanf(name + 1, "%2x%2x%2x%2x%2x%2x", v, v + 1, v + 2, v + 3, v + 4, v + 5) != 6) return;
  c.key.kind = name[0];
  for (int i = 0; i < 6; i++) c.key.id[i] = v[i];
  c.name[0] = 0;
  scan(name, [&](uint8_t type, const uint8_t* b, int len) {
    Msg m;
    if (type == R_MSG && unpackMsg(b, len, m)) {
      c.count++;
      if (!m.out) c.unread++;
      if (m.id >= _next_id) _next_id = m.id + 1;
      if (forHome(c, m)) c.last_in = m;
      c.last = std::move(m);
    } else if (type == R_STATE && len == 5 && r32(b) == c.last.id) c.last.state = b[4];
    else if (type == R_READ) c.unread = 0;
    else if (type == R_MUTED && len == 1) c.muted = b[0];
    else if (type == R_NAME) { int n = std::min(len, 32); memcpy(c.name, b, n); c.name[n] = 0; }
  });
  // sending ended with the restart: the radio no longer waits for that ACK
  if (c.last.state == ST_SENDING) c.last.state = ST_FAILED;
  _convs.push_back(std::move(c));
}

void MsgStore::begin() {
  _convs.clear(); _open.clear(); _open_idx = -1; _next_id = 1;
  std::vector<std::string> names;
  _fs.list([](const char* n, void* a) { ((std::vector<std::string>*)a)->push_back(n); }, &names);
  for (auto& n : names) {
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".tmp") == 0) _fs.remove(n.c_str());   // a trim cut by a power loss
    else load(n.c_str());
  }
  _live = _next_id;
}

int MsgStore::find(const ConvKey& k) const {
  for (int i = 0; i < count(); i++) if (_convs[i].key == k) return i;
  return -1;
}
int MsgStore::ensure(const ConvKey& k, const char* name) {
  int i = find(k);
  if (i < 0) { Conv c; c.key = k; c.name[0] = 0; _convs.push_back(c); i = count() - 1; }
  Conv& c = _convs[i];
  if (name && name[0] && strncmp(c.name, name, 32) != 0) {
    snprintf(c.name, sizeof(c.name), "%s", name);
    if (c.count || c.muted) { char f[24]; fileName(k, f); put(f, R_NAME, (const uint8_t*)c.name, strlen(c.name)); }
  }
  return i;
}

uint32_t MsgStore::add(int conv, Msg m) {
  Conv& c = _convs[conv];
  char f[24];
  fileName(c.key, f);
  m.id = _next_id;
  makeRoom();
  if (c.count == 0 && c.name[0]) put(f, R_NAME, (const uint8_t*)c.name, strlen(c.name));
  if (c.count == 0 && c.muted) { uint8_t on = 1; put(f, R_MUTED, &on, 1); }
  if (!writeMsg(f, m)) return 0;
  _next_id++;
  c.count++;
  if (!m.out) c.unread++;
  if (forHome(c, m)) c.last_in = m;
  c.last = m;
  uint32_t id = m.id;
  if (conv == _open_idx) {
    _open.push_back(std::move(m));
    if ((int)_open.size() > WINDOW + 50) _open.erase(_open.begin(), _open.begin() + 50);
  }
  if (c.key.kind == 'c' && c.count >= 2 * CHANNEL_KEEP) trim(conv, CHANNEL_KEEP);
  return id;
}

void MsgStore::setState(const ConvKey& k, uint32_t id, uint8_t state) {
  int i = find(k);
  if (i < 0 || !_convs[i].count) return;            // deleted meanwhile
  char f[24];
  fileName(k, f);
  uint8_t b[5];
  w32(b, id); b[4] = state;
  put(f, R_STATE, b, 5);
  if (_convs[i].last.id == id) _convs[i].last.state = state;
  if (i == _open_idx) for (auto& m : _open) if (m.id == id) m.state = state;
}
void MsgStore::markRead(int conv) {
  Conv& c = _convs[conv];
  if (!c.unread) return;
  char f[24];
  fileName(c.key, f);
  put(f, R_READ, nullptr, 0);
  c.unread = 0;
}

void MsgStore::setMuted(int conv, bool on) {
  Conv& c = _convs[conv];
  if (c.muted == on) return;
  c.muted = on;
  char f[24];
  fileName(c.key, f);
  if (!c.count) { _fs.remove(f); keepMuted(conv); return; }
  uint8_t b = on;
  put(f, R_MUTED, &b, 1);
}
// a conversation without messages leaves a file only for this, and with its name: after a restart it would have none
void MsgStore::keepMuted(int conv) {
  const Conv& c = _convs[conv];
  if (!c.muted) return;
  char f[24]; uint8_t on = 1;
  fileName(c.key, f);
  if (c.name[0]) put(f, R_NAME, (const uint8_t*)c.name, strlen(c.name));
  put(f, R_MUTED, &on, 1);
}

void MsgStore::clear(int conv) {
  Conv& c = _convs[conv];
  char f[24];
  fileName(c.key, f);
  _fs.remove(f);
  c.count = c.unread = 0; c.last = c.last_in = Msg{};
  keepMuted(conv);
  _open.clear(); _open_idx = -1;
}
void MsgStore::drop(int conv) { _convs[conv].muted = false; clear(conv); _convs.erase(_convs.begin() + conv); }

const std::vector<Msg>& MsgStore::open(int conv) {
  if (conv == _open_idx) return _open;
  _open.clear();
  _open_idx = conv;
  char f[24];
  fileName(_convs[conv].key, f);
  if (_convs[conv].count == 0) return _open;
  // only the end of a long one: this is what a press on it waits for. Unless the end holds too few, which has not been seen
  static constexpr long TAIL = 160 * 1024;
  long from = std::max(0L, _fs.size(f) - TAIL);
  auto take = [&](uint8_t type, const uint8_t* b, int len) {
    Msg m;
    if (type == R_MSG && unpackMsg(b, len, m)) {
      _open.push_back(std::move(m));
      if ((int)_open.size() > WINDOW + 50) _open.erase(_open.begin(), _open.begin() + 50);
    } else if (type == R_STATE && len == 5) {
      for (int i = (int)_open.size() - 1; i >= 0; i--) if (_open[i].id == r32(b)) { _open[i].state = b[4]; break; }
    }
  };
  scan(f, take, from);
  if (from && (int)_open.size() < WINDOW) { _open.clear(); scan(f, take); }
  for (auto& m : _open) if (m.state == ST_SENDING && m.id < _live) m.state = ST_FAILED;       // sending ended with the restart
  if (!_open.empty()) _open.back().state = _convs[conv].last.state;
  return _open;
}

// Keeps the last 'keep' messages: they go to a new file, which then takes the old one's name in one step.
bool MsgStore::trim(int conv, int keep) {
  Conv& c = _convs[conv];
  char f[24], t[24];
  fileName(c.key, f);
  snprintf(t, sizeof(t), "%.13s.tmp", f);
  _fs.remove(t);
  // states come after their message, so they are read first
  std::vector<std::pair<uint32_t, uint8_t>> states;
  int all = 0, read_to = 0;              // so many messages stand before the last read mark, ours between the unread ones too
  scan(f, [&](uint8_t type, const uint8_t* b, int len) {
    if (type == R_STATE && len == 5) states.push_back({r32(b), b[4]});
    else if (type == R_MSG) all++;
    else if (type == R_READ) read_to = all;
  });
  int skip = c.count - keep, seen = 0, kept = 0, unread = 0;
  bool ok = put(t, R_NAME, (const uint8_t*)c.name, strlen(c.name));
  if (c.muted) { uint8_t on = 1; ok = ok && put(t, R_MUTED, &on, 1); }
  bool marked = false;
  scan(f, [&](uint8_t type, const uint8_t* b, int len) {
    if (type != R_MSG || !ok) return;
    if (++seen <= skip) return;
    Msg m;
    if (!unpackMsg(b, len, m)) return;
    for (auto& s : states) if (s.first == m.id) m.state = s.second;
    if (!marked && seen > read_to) { ok = put(t, R_READ, nullptr, 0); marked = true; }
    ok = ok && writeMsg(t, m);
    if (marked && !m.out) unread++;
    kept++;
  });
  if (ok && !marked) ok = put(t, R_READ, nullptr, 0);
  if (!ok || !_fs.rename(t, f)) { _fs.remove(t); return false; }
  c.count = kept;
  c.unread = unread;
  return true;
}

// The flash is nearly full: channels shrink first, then the longest direct conversation loses its older half.
void MsgStore::makeRoom() {
  static constexpr long RESERVE = 256 * 1024;
  if (_fs.freeBytes() >= RESERVE) return;
  for (int i = 0; i < count(); i++)
    if (_convs[i].key.kind == 'c' && _convs[i].count > 200 && trim(i, 200) && _fs.freeBytes() >= RESERVE) return;
  int big = -1;
  for (int i = 0; i < count(); i++)
    if (_convs[i].key.kind == 'd' && _convs[i].count > 100 && (big < 0 || _convs[i].count > _convs[big].count)) big = i;
  if (big >= 0) trim(big, _convs[big].count / 2);
}

int MsgStore::unreadTotal() const { int n = 0; for (auto& c : _convs) if (!c.muted) n += c.unread; return n; }
std::vector<int> MsgStore::byTime() const {
  std::vector<int> v(_convs.size());
  for (int i = 0; i < count(); i++) v[i] = i;
  std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return _convs[a].last.id > _convs[b].last.id; });
  return v;
}

}  // namespace l2
