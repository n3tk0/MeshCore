// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The difference between two firmware images, in the form a repeater applies (detools, sequential, heatshrink 8/7: the
// app's android/delta makes the same). bsdiff's method, but the matches come from a table of 8-byte pieces instead of a
// sorted list of every suffix: that needs about 1.8 MB for an image of 1.3 MB and not eight times its size.
#include <stdint.h>
#include <stddef.h>

namespace l2 {

struct DeltaMem {                                       // on the device both come from the PSRAM
  void* (*take)(size_t n);
  void (*give)(void* p);
};
size_t deltaMemory(uint32_t old_size);                  // what deltaMake() takes besides the images and the result
// Writes the delta to out. Its size; 0 = there is not enough memory or room, or tick said false.
// tick: thousandths done, called some hundred times.
uint32_t deltaMake(const uint8_t* old_img, uint32_t old_size, const uint8_t* new_img, uint32_t new_size, uint8_t* out, uint32_t max, const DeltaMem& mem, bool (*tick)(void*, int), void* arg);
bool deltaCheck(const uint8_t* old_img, uint32_t old_size, const uint8_t* new_img, uint32_t new_size, const uint8_t* patch, uint32_t patch_size);   // it gives the new image

}  // namespace l2
