// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Files that come over Wi-Fi: the page the device shows to a browser, what the browser may ask (all that is on the card, both ways), and the list of ready maps
// on GitHub. The page sends a file in pieces and first asks how much of it is here, so a break costs one piece.
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace l2 {

struct WebAsk {
  std::string method, path, name, dir, ticket, code;  // name: of the file, as the browser has it. dir: the folder on the card, "" = its beginning
  uint32_t at = 0, size = 0, stamp = 0, length = 0;   // where the piece begins, the whole file, when it was changed, the piece
  uint32_t from = 0, to = 0xFFFFFFFF; bool ranged = false;      // a part of a file that goes out, both ends in
};
bool webAsk(const char* head, size_t n, WebAsk& out); // the lines before the first empty one; false = nothing we understand

enum WebKind : uint8_t { WK_NONE, WK_MAP, WK_GARMIN, WK_TRACK, WK_FIRMWARE, WK_HEIGHTS, WK_FILE };
WebKind webKind(const std::string& name, std::string& safe);       // safe: the name it gets on the card
std::string webSafe(const std::string& name);         // a name that FAT32 takes; "" = nothing is left of it
bool webPath(std::string& path);                      // of a file or a folder on the card, without the slashes around it; false = it leads elsewhere
WebKind webPlace(const std::string& dir, const std::string& name, std::string& to);   // where a file sent into that folder goes. Maps, routes and a new version sent to the beginning find their place themselves
struct WebFile { std::string name; uint32_t size = 0; bool dir = false; };
bool webHides(const std::string& name);               // what is ours and not whole, or of the computer's own
std::string webList(const std::vector<WebFile>& l, bool more);
std::string webPercent(const std::string& s);         // for a header or an address
std::string webPart(const std::string& name, uint32_t size, uint32_t stamp);      // the file while it comes; another file has another name
std::string webText(const std::string& s);            // for JSON
std::string webPage(bool english);

// the code shown on the screen; after some wrong ones nobody is let in any more
class WebGate {
public:
  static constexpr int WRONG_MAX = 8;
  void begin(uint32_t random) { for (int i = 0; i < 6; i++) { _code[i] = '0' + random % 10; random /= 10; } _wrong = 0; }
  const char* code() const { return _code; }
  bool shut() const { return _wrong >= WRONG_MAX; }
  bool open(const std::string& c) { if (shut()) return false; if (c == _code) { _wrong = 0; return true; } _wrong++; return false; }
private:
  char _code[7] = {0}; int _wrong = 0;
};

struct ReadyMap { std::string file, bg, en; uint32_t date = 0, size = 0; uint8_t sha[32]; };
void readyMaps(const char* json, size_t n, std::vector<ReadyMap>& out);           // maps.json

}  // namespace l2
