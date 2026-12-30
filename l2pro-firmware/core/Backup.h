// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A copy of everything the device keeps, sealed with a password: one file that holds many.
//   "L2BK" 1, rounds of the key (4), salt (16); then pieces of up to CHUNK bytes, each: length (2), the bytes in AES-128-CTR,
//   16 bytes of HMAC-SHA256 over the header's salt, the number of the piece, its length and its bytes. The top bit of the
//   length marks the last piece, so a file that was cut, mixed or changed is never taken for a whole one.
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace l2 {

// given by the device (mbedTLS) and by the tests (OpenSSL): PBKDF2 with HMAC-SHA256
void backupKey(const char* password, const uint8_t salt[16], uint32_t rounds, uint8_t out[48]);

class ByteFile {   // of the card
public:
  virtual ~ByteFile() {}
  virtual bool write(const void* d, int n) = 0;
  virtual int read(void* d, int n) = 0;      // fewer than n only at the end
};

class Sealed {
public:
  static constexpr int CHUNK = 2048, MIN_PASSWORD = 6;
  static constexpr uint32_t ROUNDS = 20000;
protected:
  uint8_t _k[48], _salt[16];
  uint32_t _n = 0;
  std::vector<uint8_t> _b;
  void crypt(uint8_t* d, int n);                              // the piece number _n
  void tag(const uint8_t* d, int n, uint16_t len, uint8_t out[16]);
};
class SealedOut : public Sealed {
  ByteFile& _f; bool _ok = false;
  bool flush(bool last);
public:
  explicit SealedOut(ByteFile& f) : _f(f) {}
  bool begin(const char* password, const uint8_t salt[16]);   // the salt: random, new for every copy
  bool put(const void* d, int n);
  bool end();
};
class SealedIn : public Sealed {
  ByteFile& _f; size_t _at = 0; bool _last = false, _bad = false;
  bool next();
public:
  explicit SealedIn(ByteFile& f) : _f(f) {}
  enum Open : uint8_t { OK, NOT_OURS, WRONG };                // WRONG: the password, or the first piece is damaged
  Open begin(const char* password);
  bool get(void* d, int n);                                   // all of them or nothing
  bool finished();                                            // everything was read and it is whole
};

// inside: for each file a FileHead and its bytes; a head with disk 0 ends the list
struct FileHead { uint8_t disk = 0, name_len = 0; uint32_t size = 0; char name[64] = {0}; };
bool putHead(SealedOut& o, const FileHead& h);
bool getHead(SealedIn& i, FileHead& h);

}  // namespace l2
