#pragma once

#include <stdint.h>

// SIDE_FSK: 1 = built in. On by default only where LoRa OTA runs (nRF52, ESP32); -D SIDE_FSK=0 leaves it out
// (boards with full flash): the radio then refuses sf 0 and the app stays on LoRa.
#ifndef SIDE_FSK
  #if !defined(NO_LORA_OTA) && (defined(NRF52_PLATFORM) || defined(ESP32))
    #define SIDE_FSK 1
  #else
    #define SIDE_FSK 0
  #endif
#endif

// `gfsk test` on the companion, to check a board's GFSK and BUSY line: ~1 KB, only where the env asks for it
#ifndef SIDE_FSK_TEST
  #define SIDE_FSK_TEST 0
#endif

// 64-bit preamble (32 until 2026-12-31; both understand each other): time for the receiver's gain to settle
#define SIDE_FSK_PREAMBLE_BITS  64
// 32-bit sync word "MCOT": with 16 bits a wide (234 kHz) receiver locks on noise too often
#define SIDE_FSK_SYNC_LEN       4

// from the preamble seen until the sync word must be there
inline uint32_t sideFskPreambleMs(float kbps) {
  return (uint32_t)((SIDE_FSK_PREAMBLE_BITS + SIDE_FSK_SYNC_LEN * 8) / kbps) + 5;   // 4.8 kbps: 25 ms, 100: 5 ms
}
// from the sync word until the longest packet is in: payload + CRC + sync + preamble + length
inline uint32_t sideFskPayloadMs(float kbps) {
  return (uint32_t)((255 + 2 + SIDE_FSK_SYNC_LEN + SIDE_FSK_PREAMBLE_BITS / 8 + 1) * 8 / kbps) + 10;
}
