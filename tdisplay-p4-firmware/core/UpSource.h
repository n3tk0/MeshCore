// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Where a repeater's new firmware comes from: what our releases on GitHub say about themselves, and the frames with which
// the phone app hands over a prepared package (CMD_UI_FRAME of MeshCore's companion, ota/L2Package.kt in the app).
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>
#include "RepUpdate.h"

namespace l2 {

// ---- GitHub

std::vector<std::string> releaseTags(const char* json, size_t n);   // of the answer of git/matching-refs; the newest first
std::string releaseTagOf(const char* ident);                        // "v1.19.0-r10-c445ba4 24 Dec 2026|env" -> "repeaters-v1.19.0-r10"
struct ReleaseFile { std::string env, file; uint32_t size = 0; uint8_t sha[32]; };
// in ota-manifest.json: the image with this sha, or (sha null) the one of this board
bool releaseFile(const char* json, size_t n, const uint8_t* sha, const char* env, ReleaseFile& out);

// ---- the phone

// Every frame begins with one of these; the answer is [op][status][...]
enum UpFrame : uint8_t {
  PF_CAPS,        // -> [version 1]
  PF_BEGIN,       // [size 4] of the whole package, header included
  PF_DATA,        // [offset 4][bytes] -> [the offset it waits for 4]
  PF_END,         // checks and keeps it
  PF_PROGRESS,    // [thousandths 2] of the preparing in the phone
  PF_FAIL,        // [UpNo]
  PF_VERSIONS,    // [1 = the first | 2 = the last][names, each with a \n]
  PF_POLL,        // -> what the device wants (see wanted()), nothing when it wants nothing. The same comes as a push
};
enum UpFrameStatus : uint8_t { PS_OK, PS_BAD, PS_MEMORY, PS_BROKEN, PS_SPACE, PS_OFFSET };
enum UpNo : uint8_t { UN_OTHER, UN_NO_INTERNET, UN_NO_VERSION, UN_NOT_OURS, UN_NEWEST };
constexpr int UP_FRAME_MAX = 175;

struct UpWish { uint8_t key[6]; char name[33]; UpInfo info; char tag[24]; bool list; };

class UpPhone {
public:
  virtual ~UpPhone() {}
  // the phone's app is there and knows these frames
  bool known() const { return _known; }
  void gone();                                          // the connection ended
  int frame(uint32_t ms, const uint8_t* d, int n, uint8_t* out);
  void want(uint32_t ms, const UpWish& w);
  void cancel();                                        // also after the end: forgets what came
  int wanted(uint8_t* out) const;                       // the frame that asks the phone; 1 byte (0) = nothing any more
  int state(uint32_t ms, const char*& note);            // as Host::upFetching()
  const UpPackage& got() const { return _got; }
  const std::vector<std::string>& versions() const { return _vers; }
  bool loading() const { return _buf != nullptr; }

protected:
  virtual uint8_t* take(size_t n) = 0;
  virtual void give(uint8_t* p) = 0;
  virtual void sha256(const uint8_t* d, size_t n, uint8_t out[32]) = 0;
  virtual bool keep(const uint8_t* file, size_t n) = 0;   // for good; also one nobody asked for

private:
  bool _known = false, _list = false;
  UpWish _w{};
  int _st = 0; const char* _note = "";                  // 0 = nothing asked for
  uint32_t _at = 0; bool _heard = false;
  uint8_t* _buf = nullptr; uint32_t _size = 0, _have = 0;
  UpPackage _got{};
  std::vector<std::string> _vers;
  void end(int st, const char* note) { _st = st; _note = note; }
  void drop() { if (_buf) give(_buf); _buf = nullptr; }
  uint8_t finish();
};

}  // namespace l2
