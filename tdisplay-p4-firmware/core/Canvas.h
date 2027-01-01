// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Our own drawing layer: a frame in RGB565, anti-aliased text, icons and round rectangles. No Arduino, no LVGL: the
// same code draws on the device and in the simulator (sim/).
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <string>
#include "icons.h"

namespace l2 {

struct Glyph { uint16_t cp; uint16_t adv16; uint32_t ofs; uint8_t w, h; int8_t x, y; };   // adv16: advance x 16
struct Font { const Glyph* g; uint16_t n; uint8_t ascent, height; const Font* up[3]; };   // up: what stands for it when the text is larger
extern const Font F13, F14, F14B, F15, F16B, F17B, F18, F19B, F20, F22, F30B, F64B;
extern const Font F16, F20M, F22M, F24M, F24B;                                          // only as up

constexpr uint16_t rgb(uint32_t c) { return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F); }

// from a to b, k of 0..1 of the way
inline uint16_t mix(uint16_t a, uint16_t b, float k) {
  int r = (a >> 11) + (int)(((b >> 11) - (a >> 11)) * k + 32.5f) - 32, g = (a >> 5 & 63) + (int)(((b >> 5 & 63) - (a >> 5 & 63)) * k + 64.5f) - 64, l = (a & 31) + (int)(((b & 31) - (a & 31)) * k + 32.5f) - 32;
  return r << 11 | g << 5 | l;
}

// next code point of a UTF-8 string; a broken byte becomes U+FFFD and is skipped
uint32_t nextCp(const char*& s);

// One sign as a person sees it: a letter, or an emoji with all its parts (skin, joined ones, a flag). EMO + n is a picture of ours.
constexpr uint32_t EMO = 0x200000; constexpr int EMOJIS = 108, EMO_SIZE = 18;
// The screens are written for a frame of points (284 x 616 upright on the T-Display P4); each point is K x K pixels of the
// panel. The letters, icons and emoji are made for the pixels (tools/gen_assets.py, PX), so they stay sharp.
constexpr int K = PX;
extern const char* const EMOJI_TEXT[EMOJIS];   // in the order of the keyboard
uint32_t nextSign(const char*& s);
void clipText(std::string& s, size_t bytes);     // cut at the end of a letter
size_t lastSign(const char* s);                // where the last one begins
void dropSign(std::string& s);                   // the last one goes

class Canvas {
  uint16_t* _px = nullptr;
  int _w = 0, _h = 0, _pw = 0;                  // in points; _pw: pixels in a row
  int _cx0 = 0, _cy0 = 0, _cx1 = 0, _cy1 = 0;   // clip
  // Larger text: below _top (the header) and above the last _foot rows (the bar) everything is drawn _span / _lspan times higher,
  // so that rows, buttons and the space between the lines grow with the letters. h(), y and the heights of the callers stay as they are.
  int _lh = 0, _top = 0, _foot = 0, _span = 0, _lspan = 0; bool _list = false;   // _span 0: nothing is stretched; _list: a clip is set, rows go under its edges
  void blend(int x, int y, uint16_t c, int a);   // a 0..15, one point
  void pblend(int x, int y, uint16_t c, int a);  // one pixel
  void box(int x, int y, int w, int h, uint16_t c);          // on the points, as they are
  void pbox(int x, int y, int w, int h, uint16_t c);         // on the pixels
  void emoji(int i, int x, int y);
  void alpha4(int x, int y, int w, int h, uint32_t ofs, uint16_t c);
public:
  int overflows = 0;   // texts cut at the right edge of the frame (checked by the simulator)
  void attach(uint16_t* px, int pw, int ph) { _px = px; _pw = pw; _w = pw / K; _h = _lh = ph / K; _span = 0; noClip(); }   // the size in pixels
  void stretch(int percent, int top, int foot);              // 100 = not
  int low = 0;                                             // where the lowest text ends, in pixels
  int real(int y) const {                                    // where on the screen
    if (!_span || (!_list && y <= _top)) return y;
    if (!_list && y >= _top + _lspan) return y - _lh + _h;
    const int n = (y - _top) * _span * 2 + _lspan, d = _lspan * 2; return _top + (n >= 0 ? n / d : -((d - 1 - n) / d));
  }
  int length(int d) const { return _span ? d * _lspan / _span : d; }      // so many pixels of the screen are so many for the callers
  uint16_t* pixels() { return _px; }
  int w() const { return _w; }
  int h() const { return _lh; }
  uint16_t* pixels() const { return _px; }
  int pixelRows() const { return _h; }      // h() is fewer when the letters are larger; in points
  int physW() const { return _pw; }         // the frame in pixels of the panel
  int physH() const { return _h * K; }
  void clip(int x, int y, int w, int h);
  void noClip() { _cx0 = _cy0 = 0; _cx1 = _w; _cy1 = _h; _list = false; }
  void fill(int x, int y, int w, int h, uint16_t c);
  void clear(uint16_t c) { box(0, 0, _w, _h, c); }
  void hline(int y, uint16_t c) { fill(0, y, _w, 1, c); }
  static constexpr int ROUND_MAX = 24;                      // no corner is rounder than this
  void round(int x, int y, int w, int h, int r, uint16_t c);
  void ring(int cx, int cy, int r, int width, uint16_t c);   // thin circle, for the contour lines
  void dot(int x, int y, uint16_t c, int a) { blend(x, y, c, a); }   // a 0..15
  void icon(Icon i, int x, int y, int size, uint16_t c);     // size 16, 18, 22 or 26
  // y is the top of the line; returns the x after the text. max_w > 0: ends with "…" when it does not fit
  int text(const Font& f, int x, int y, const char* s, uint16_t c, int max_w = 0);
  // with the smaller letters when the others do not fit
  int textFit(const Font& f, const Font& small, int x, int y, const char* s, uint16_t c, int max_w) { bool k; { Size z(0); k = textW(f, s) > max_w; } return text(k ? small : f, x, y + (k ? (f.height - small.height + 1) / 2 : 0), s, c, max_w); }
#ifndef ARDUINO
  static void (*on_text)(int x, int y, int w, int h, const char*); static void (*on_box)(int x, int y, int w, int h);   // and for texts over each other
  static void (*on_cut)(const char*);                  // the simulator looks for texts of ours that do not fit
#endif
  void textR(const Font& f, int x_right, int y, const char* s, uint16_t c, int from = 0) { Size k(fits(f, s, x_right - from)); text(f, x_right - textW(f, s), y, s, c); }
  void textC(const Font& f, int x_mid, int y, const char* s, uint16_t c, int max_w = 0) { Size k(fits(f, s, max_w ? max_w : 2 * (x_mid < _w - x_mid ? x_mid : _w - x_mid))); text(f, x_mid - textW(f, s) / 2, y, s, c); }
  // How large the letters are: 0 as the screens are drawn, 1..3 larger (Font::up). One interface, one size: it is for all canvases.
  static int size;
  struct Size { int was; explicit Size(int most) : was(size) { if (most < size) size = most; } ~Size() { size = was; } Size(const Size&) = delete; Size& operator=(const Size&) = delete; };   // not larger than that here
  static const Font& up(const Font& f) { return size && f.up[size - 1] ? *f.up[size - 1] : f; }
  static int fits(const Font& f, const char* s, int w) { for (int k = size; k > 0; k--) { Size z(k); if (textW(f, s) <= w) return k; } return 0; }   // the largest size with which it does
  static int both(const Font& f, const char* s, const Font& g, const char* t, int w) { for (int k = size; k > 0; k--) { Size z(k); if (textW(f, s) + textW(g, t) <= w) return k; } return 0; }   // the same for two texts of one line
  static int textW(const Font& f, const char* s, const char* end = nullptr);
};

// Sends the rows that changed: send(y, rows, pixels), and remembers them in shown. Never more than PIECE pixels at once: the
// driver of the panel (LovyanGFX, NV3031B) cuts a longer picture in parts and begins each of them at the top again.
constexpr int PIECE = 32767;
inline bool sameRow(const uint16_t* a, const uint16_t* b, int w) {      // both begin at a whole word, and w is even
  typedef const uint32_t __attribute__((may_alias)) two;
  two *p = (two*)a, *q = (two*)b, *e = p + w / 2;
  for (; e - p >= 4; p += 4, q += 4) if ((p[0] ^ q[0]) | (p[1] ^ q[1]) | (p[2] ^ q[2]) | (p[3] ^ q[3])) return false;
  for (; p < e; p++, q++) if (*p != *q) return false;
  return true;
}
template <class F> void changedRows(const uint16_t* frame, uint16_t* shown, int w, int h, bool all, F send) {
  const size_t row = w * 2; const int most = PIECE / w;
  for (int y = 0; y < h;) {
    if (!all && sameRow(frame + y * w, shown + y * w, w)) { y++; continue; }
    int y0 = y;
    do { memcpy(shown + y * w, frame + y * w, row); y++; } while (y < h && y - y0 < most && (all || !sameRow(frame + y * w, shown + y * w, w)));
    send(y0, y - y0, frame + y0 * w);
  }
}

// word wrap: length in bytes of the first line of s that fits in max_w (0 only for an empty string)
int wrapLine(const Font& f, const char* s, int max_w, int* skip);
int countLines(const Font& f, const char* s, int max_w);

}  // namespace l2
