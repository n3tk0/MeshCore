// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A QR code: bytes, the lowest level of correction, up to 271 of them. Written from the public description (ISO 18004).
#include <stdint.h>
#include <string>
#include <vector>

namespace l2 {

struct Qr {
  int size = 0;                       // modules on a side, 0 = the text is too long
  std::vector<uint8_t> dark;          // size x size
  explicit Qr(const std::string& s, int mask = -1);   // mask 0..7, -1 = the one that reads best
  bool at(int x, int y) const { return dark[y * size + x]; }
};
std::string urlText(const char* s);   // for a name in a link

}  // namespace l2
