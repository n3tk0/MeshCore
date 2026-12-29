#pragma once
// test stand-in for the nRF52 core's common_func.h: only what our InternalFS flash_cache.c uses
#include <stdint.h>
#define minof(a, b) ((a) < (b) ? (a) : (b))
static inline uint32_t min32(uint32_t x, uint32_t y) { return (x < y) ? x : y; }
