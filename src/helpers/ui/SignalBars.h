#pragma once

#include <helpers/ui/DisplayDriver.h>

// Signal bars for the companion UIs: the LoRa OTA app's link bars (LinkQuality.bars), 5 from 10 dB,
// 4 from 5, 3 from 0, 2 from -7.5, 1 below. An up arrow is how a repeater next to us heard us, a down
// arrow how we heard it (MyMesh::signalReading()).
inline int signalLinkBars(int8_t snr4) {
  float snr = snr4 / 4.0f;
  return snr >= 10 ? 5 : snr >= 5 ? 4 : snr >= 0 ? 3 : snr >= -7.5f ? 2 : 1;
}

// width of one arrow + bars group for a status row h pixels high (8..16)
inline int signalLinkWidth(int h) {
  int head = h >= 14 ? 2 : 1, bw = h >= 14 ? 2 : 1;
  return (2 * head + 1) + 1 + 5 * (bw + 1) - 1;
}

// draws the arrow and 5 bars at x, y in the current colour; not known: the bars' empty bases
inline void drawSignalLink(DisplayDriver& d, int x, int y, int h, bool up, bool known, int8_t snr4) {
  int head = h >= 14 ? 2 : 1, bw = h >= 14 ? 2 : 1;
  int cx = x + head;
  for (int r = 0; r <= head; r++) d.fillRect(cx - r, up ? y + r : y + h - 1 - r, 2 * r + 1, 1);
  if (up) d.fillRect(cx, y + head + 1, 1, h - head - 1);
  else d.fillRect(cx, y, 1, h - head - 1);
  int bars = known ? signalLinkBars(snr4) : 0;
  int bx = x + 2 * head + 2;
  for (int i = 0; i < 5; i++, bx += bw + 1) {
    int bh = 2 + i * (h - 2) / 4;
    if (i < bars) d.fillRect(bx, y + h - bh, bw, bh);
    else d.fillRect(bx, y + h - 1, bw, 1);
  }
}

// both groups (up, then down) ending at right_x; returns the new left edge, or right_x when the
// mesh shows no bars (setting off or transmit off)
template <class M>
inline int drawSignalBarsLeftOf(DisplayDriver& d, M* mesh, int right_x, int y, int h) {
  if (mesh == NULL || !mesh->signalShown()) return right_x;
  int8_t out4 = 0, in4 = 0;
  bool known = mesh->signalReading(out4, in4);
  int w = signalLinkWidth(h);
  int x = right_x - w;
  drawSignalLink(d, x, y, h, false, known, in4);
  x -= w + 2;
  drawSignalLink(d, x, y, h, true, known, out4);
  return x - 2;
}
