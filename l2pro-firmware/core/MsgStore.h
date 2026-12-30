// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The message log on the device. One append-only file per conversation, so a power cut can only lose the record being
// written; every record has its own CRC and reading goes on after a damaged one. The phone app has no part in this: it
// empties its own queue, never this log.
//   direct messages: all are kept (the oldest go only when the flash is full)
//   channels: at least the last CHANNEL_KEEP
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace l2 {

class LogFs {   // LittleFS on the device, a folder in the tests
public:
  virtual ~LogFs() {}
  virtual void list(void (*cb)(const char* name, void* arg), void* arg) = 0;
  virtual long size(const char* name) = 0;   // -1 = no such file
  virtual int read(const char* name, long ofs, uint8_t* buf, int len) = 0;
  virtual bool append(const char* name, const uint8_t* buf, int len) = 0;   // on disk when it returns
  virtual bool rename(const char* from, const char* to) = 0;               // replaces 'to' in one step
  virtual void remove(const char* name) = 0;
  virtual long freeBytes() = 0;
};

enum MsgState : uint8_t { ST_NONE, ST_SENDING, ST_SENT, ST_DELIVERED, ST_FAILED };
constexpr int MAX_TEXT = 200;

struct ConvKey {
  uint8_t kind;    // 'd' = direct, 'c' = channel
  uint8_t id[6];   // public key prefix, or a hash of the channel
  bool operator==(const ConvKey& o) const;
};
struct Msg {
  uint32_t id = 0, ts = 0;
  uint8_t out = 0, state = ST_NONE, hops = 0xFF, mention = 0;   // hops 0xFF = direct route
  int8_t snr4 = 0;
  std::string text;
};
struct Conv {
  ConvKey key;
  char name[33];
  Msg last;               // id 0 = no messages yet
  Msg last_in;            // the last received one, for Home (channels: the last that mentions us)
  int unread = 0;
  int count = 0;          // messages in the file
  bool muted = false;     // its messages do not count as new
};

class MsgStore {
  LogFs& _fs;
  std::vector<Conv> _convs;
  std::vector<Msg> _open;
  int _open_idx = -1;
  uint32_t _next_id = 1, _live = 1;          // _live: from this one on they are of this start, the radio may still wait for their ACK

  template <class F> bool scan(const char* name, F f, long ofs = 0);
  bool put(const char* name, uint8_t type, const uint8_t* body, int len);
  bool writeMsg(const char* name, const Msg& m);
  bool trim(int conv, int keep);
  void makeRoom();
  void keepMuted(int conv);
  void load(const char* name);
  static void fileName(const ConvKey& k, char* out);
public:
  static constexpr int CHANNEL_KEEP = 500;   // trimmed back to this when twice as many
  static constexpr int WINDOW = 500;         // messages of the open conversation held in memory

  explicit MsgStore(LogFs& fs) : _fs(fs) {}
  void begin();
  int count() const { return (int)_convs.size(); }
  const Conv& at(int i) const { return _convs[i]; }
  int find(const ConvKey& k) const;
  int ensure(const ConvKey& k, const char* name);          // the conversation, made if missing; also takes a new name
  uint32_t add(int conv, Msg m);                           // returns the id, 0 = not stored
  void setState(const ConvKey& k, uint32_t id, uint8_t state);
  void markRead(int conv);
  void setMuted(int conv, bool on);
  void clear(int conv);                                    // its messages are deleted
  void drop(int conv);                                     // and it leaves the list; the numbers after it change
  const std::vector<Msg>& open(int conv);                  // oldest first
  int unreadTotal() const;
  std::vector<int> byTime() const;                         // newest first, empty conversations last
};

}  // namespace l2
