// SPDX-License-Identifier: GPL-3.0-only
// The colours. The first theme is drawn by hand; the others are made from one accent colour, as in the Android app:
// every role keeps its lightness, so the contrast is the same, and takes the hue of the accent.
#include "App.h"
#include <math.h>

namespace l2 {

static const Theme LIGHT = {rgb(0xF5F6EE), rgb(0xE6EADB), rgb(0xAEB8A0), rgb(0x17211B), rgb(0x4C584F), rgb(0xB03A08), rgb(0xFFFFFF), rgb(0x1F6B3F), rgb(0xD5E5C6), rgb(0xE3E8D6), rgb(0xFFFFFF), rgb(0xA3002B)};   // the last one, what went wrong, is a dark red apart from the accent
static const Theme DARK = {rgb(0x251A12), rgb(0x3A2A1F), rgb(0x6B5140), rgb(0xF7EDDF), rgb(0xD6C2AE), rgb(0xFF9A5C), rgb(0x251A12), rgb(0xA8D48A), rgb(0x5C3B26), rgb(0x36271C), rgb(0x2E2117), rgb(0xFF7482)};
const uint32_t SEEDS[COLORS] = {0xB03A08, 0x2E7D32, 0x1E6FD9, 0x00897B, 0x3F51B5, 0x7E57C2, 0xD6578F, 0x795548, 0x607D8B};
const char* const COLOR_NAMES[COLORS] = {"Оранжев", "Зелен", "Син", "Тюркоаз", "Индиго", "Лилав", "Розов", "Кафяв", "Сив"};

static float lin(int v) { float c = v / 255.f; return c <= .04045f ? c / 12.92f : powf((c + .055f) / 1.055f, 2.4f); }
static void toLch(uint32_t c, float& C, float& h) {   // OKLab
  float r = lin(c >> 16 & 255), g = lin(c >> 8 & 255), b = lin(c & 255);
  float l = cbrtf(.4122215f * r + .5363325f * g + .0514460f * b), m = cbrtf(.2119035f * r + .6806995f * g + .1073970f * b), s = cbrtf(.0883025f * r + .2817188f * g + .6299787f * b);
  float a = 1.9779985f * l - 2.4285922f * m + .4505937f * s, q = .0259040f * l + .7827718f * m - .8086758f * s;
  C = sqrtf(a * a + q * q); h = atan2f(q, a);
}
static bool channels(float L, float C, float h, float* o) {
  float a = C * cosf(h), b = C * sinf(h);
  float l = L + .3963378f * a + .2158038f * b, m = L - .1055613f * a - .0638542f * b, s = L - .0894842f * a - 1.2914855f * b;
  l = l * l * l; m = m * m * m; s = s * s * s;
  o[0] = 4.0767417f * l - 3.3077116f * m + .2309699f * s; o[1] = -1.2684380f * l + 2.6097574f * m - .3413194f * s; o[2] = -.0041961f * l - .7034186f * m + 1.7076147f * s;
  for (int i = 0; i < 3; i++) if (o[i] < -.0005f || o[i] > 1.0005f) return false;
  return true;
}
static uint16_t lch(float L, float C, float h) {
  float o[3];
  while (!channels(L, C, h, o) && C > .002f) C *= .94f;   // the most colourful one the screen can show
  uint32_t c = 0;
  for (int i = 0; i < 3; i++) { float v = o[i] < 0 ? 0 : o[i] > 1 ? 1 : o[i]; v = v <= .0031308f ? v * 12.92f : 1.055f * powf(v, 1 / 2.4f) - .055f; c = c << 8 | (int)(v * 255 + .5f); }
  return rgb(c);
}
Theme makeTheme(int color, bool dark) {
  if (color <= 0 || color >= COLORS) return dark ? DARK : LIGHT;
  float C, h;
  toLch(SEEDS[color], C, h);
  float k = C < .1f ? C / .1f : 1;   // a grey accent gives a grey background
  Theme t = dark ? DARK : LIGHT;     // what means something keeps its colour: arrived is green, failed is red
  if (dark) {
    t.bg = lch(.215f, .030f * k, h); t.sf = lch(.295f, .042f * k, h); t.ln = lch(.45f, .055f * k, h); t.ink = lch(.95f, .015f * k, h); t.mu = lch(.81f, .03f * k, h);
    t.ac = lch(.79f, C < .13f ? C : .13f, h); t.on = t.bg; t.me = lch(.38f, .078f * k, h); t.ct = lch(.28f, .038f * k, h); t.key = lch(.255f, .034f * k, h);
  } else {
    t.bg = lch(.972f, .012f * k, h); t.sf = lch(.925f, .026f * k, h); t.ln = lch(.77f, .04f * k, h); t.ink = lch(.23f, .03f * k, h); t.mu = lch(.445f, .03f * k, h);
    t.ac = lch(.50f, C < .19f ? C : .19f, h); t.on = 0xFFFF; t.me = lch(.885f, .058f * k, h); t.ct = lch(.92f, .03f * k, h); t.key = 0xFFFF;
  }
  return t;
}

// green, yellow, red for 0..1, for the graphs
uint16_t heat(float k, bool dark) {
  uint16_t g = rgb(dark ? 0x5FB56A : 0x3F9A55), y = rgb(dark ? 0xE8C04E : 0xBC8400), r = rgb(dark ? 0xF0705A : 0xC8321E);
  k = k < 0 ? 0 : k > 1 ? 1 : k;
  return k < .5f ? mix(g, y, k * 2) : mix(y, r, k * 2 - 1);
}

}  // namespace l2
