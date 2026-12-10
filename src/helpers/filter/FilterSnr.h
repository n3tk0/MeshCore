#pragma once

// Ported from Dutch-MeshCore (github.com/Dutch-MeshCore/MeshCore, dmc-dev, e4d65919), MIT.
// Copyright (c) 2025 Scott Powell / rippleradios.com, and the Dutch-MeshCore contributors
// (Elektr0Vodka, Marco, efiten). MIT licence: see license.txt in the repository root.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Minimum SNR for relaying a flood, in quarter dB like the radio reports it (Packet::_snr). A flood heard
// this faintly is left to repeaters closer to its sender. Off by default.
#define FILTER_SNR_OFF  (-128)   // sentinel: gate off
#define FILTER_SNR_MIN  (-120)   // -30 dB
#define FILTER_SNR_MAX  80       // +20 dB

namespace SnrGate {

  // True when a packet heard at `snr_q` (quarter dB) is too weak to relay.
  inline bool tooWeak(int8_t snr_q, int8_t min_q) {
    return min_q != FILTER_SNR_OFF && snr_q < min_q;
  }

  // "off", or dB with up to two decimals ("-7", "-7.5", "4.25") inside -30..+20, rounded down to the
  // radio's quarter-dB steps.
  inline bool parse(const char* s, int8_t* out) {
    if (s == nullptr || out == nullptr || s[0] == '\0') return false;
    if (strcmp(s, "off") == 0) {
      *out = FILTER_SNR_OFF;
      return true;
    }
    const char* p = s;
    bool neg = false;
    if (*p == '-' || *p == '+') neg = *p++ == '-';
    int whole = 0, digits = 0;
    while (*p >= '0' && *p <= '9') {
      whole = whole * 10 + (*p++ - '0');
      if (++digits > 2) return false;
    }
    if (digits == 0) return false;
    int hundredths = 0;
    if (*p == '.') {
      p++;
      int fd = 0;
      while (*p >= '0' && *p <= '9') {
        if (++fd > 2) return false;
        hundredths = hundredths * 10 + (*p++ - '0');
      }
      if (fd == 0) return false;
      if (fd == 1) hundredths *= 10;
    }
    if (*p != '\0') return false;
    int h = whole * 100 + hundredths;            // hundredths of a dB
    int q = neg ? -((h + 24) / 25) : h / 25;     // quarter steps, toward -inf
    if (q < FILTER_SNR_MIN || q > FILTER_SNR_MAX) return false;
    *out = (int8_t)q;
    return true;
  }

  // Quarter dB as text: "-7.5", "4", "-0.25"; "off" for the sentinel.
  inline void format(char* out, size_t cap, int8_t q) {
    if (q == FILTER_SNR_OFF) { snprintf(out, cap, "off"); return; }
    int v = q < 0 ? -q : q;
    int frac = (v % 4) * 25;
    const char* sign = q < 0 ? "-" : "";
    if (frac == 0) snprintf(out, cap, "%s%d", sign, v / 4);
    else if (frac == 50) snprintf(out, cap, "%s%d.5", sign, v / 4);
    else snprintf(out, cap, "%s%d.%02d", sign, v / 4, frac);
  }
}
