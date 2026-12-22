#pragma once

#include <stdint.h>
#include <string.h>

// isnan() / isinf() / isfinite() may be optimised away under -ffast-math: test the bits instead.
// An exponent of all ones means infinity or NaN.

static inline bool isFiniteFloat(float v) {
  uint32_t bits;
  memcpy(&bits, &v, sizeof(bits));
  return (bits & 0x7F800000UL) != 0x7F800000UL;
}

static inline bool isFiniteDouble(double v) {
  if (sizeof(double) == sizeof(float)) return isFiniteFloat((float)v);
  uint64_t bits = 0;
  memcpy(&bits, &v, sizeof(v));
  return (bits & 0x7FF0000000000000ULL) != 0x7FF0000000000000ULL;
}
